/* SPDX-License-Identifier: BSD-3-Clause */
/* Copyright (c) 2026 W98E1KE contributors (port and changes) */
/******************************************************************************
  SPDX-License-Identifier: BSD-3-Clause

  Copyright (c) 2001-2020, Intel Corporation
  All rights reserved.

  Redistribution and use in source and binary forms, with or without
  modification, are permitted provided that the following conditions are met:

   1. Redistributions of source code must retain the above copyright notice,
      this list of conditions and the following disclaimer.

   2. Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.

   3. Neither the name of the Intel Corporation nor the names of its
      contributors may be used to endorse or promote products derived from
      this software without specific prior written permission.

  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
  POSSIBILITY OF SUCH DAMAGE.

******************************************************************************/
/*
 * pch2_nvm.c - the 82579's NVM, a region of the platform's SPI flash read
 * through the flash registers of BAR1 (docs/hw/pch2.md section 6;
 * core/design.md "pch2"). Read only: this file starts no write or erase
 * cycle and never fixes the checksum (design direction 6).
 *
 * Ported from FreeBSD sys/dev/e1000/e1000_ich8lan.c and e1000_nvm.c
 * (Intel's BSD-3 shared code): e1000_init_nvm_params_ich8lan,
 * e1000_flash_cycle_init_ich8lan, e1000_flash_cycle_ich8lan,
 * e1000_read_flash_data_ich8lan, e1000_valid_nvm_bank_detect_ich8lan,
 * e1000_read_nvm_ich8lan, e1000_validate_nvm_checksum_ich8lan and
 * e1000_validate_nvm_checksum_generic (the checks only).
 */
#include "pch2.h"
#include "../os.h"

/* e1000_init_nvm_params_ich8lan, pre-SPT (section 6.1): GFPREG gives the
 * GbE region's first and last 4 KiB sector; it holds two banks */
int pch2_nvm_init(struct e1k_hw *hw)
{
    u32 gfpreg = os_flash_rd32(hw, PCH2_FLASH_GFPREG);
    u32 first = gfpreg & PCH2_FLASH_GFPREG_BASE_MASK;
    u32 end = ((gfpreg >> 16) & PCH2_FLASH_GFPREG_BASE_MASK) + 1;

    if (end <= first) {
        os_log('E', "flash: GFPREG %08x describes no GbE region", gfpreg);
        return E1K_ERR_NVM;
    }
    hw->pch2.flash_base = first << PCH2_FLASH_SECTOR_SHIFT;
    hw->pch2.bank_words = ((end - first) << PCH2_FLASH_SECTOR_SHIFT) / 2 / 2;
    os_log('I', "flash: GFPREG %08x, GbE region at %06x, %u words per bank, HSFSTS %04x",
           gfpreg, hw->pch2.flash_base, hw->pch2.bank_words,
           os_flash_rd16(hw, PCH2_FLASH_HSFSTS));
    return E1K_OK;
}

/* e1000_flash_cycle_init_ich8lan (section 6.3 step 1) */
static int cycle_init(struct e1k_hw *hw)
{
    u16 st = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFSTS);
    u32 i;

    if (!(st & PCH2_HSFSTS_FLDESVALID)) {
        os_log('E', "flash: descriptor not valid: HSFSTS %04x", st);
        return E1K_ERR_NVM;
    }
    /* error and access error log cleared (write 1 to clear) */
    st |= PCH2_HSFSTS_FLCERR | PCH2_HSFSTS_DAEL;
    os_flash_wr16(hw, PCH2_FLASH_HSFSTS, st);
    if (!(st & PCH2_HSFSTS_FLCINPROG)) {
        os_flash_wr16(hw, PCH2_FLASH_HSFSTS, st | PCH2_HSFSTS_FLCDONE);
        return E1K_OK;
    }
    /* a cycle runs (the ME may be using the flash): wait for its end */
    for (i = 0; i < PCH2_FLASH_CYCLE_TIMEOUT; i++) {
        st = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFSTS);
        if (!(st & PCH2_HSFSTS_FLCINPROG)) {
            os_flash_wr16(hw, PCH2_FLASH_HSFSTS, st | PCH2_HSFSTS_FLCDONE);
            return E1K_OK;
        }
        os_udelay(1);
    }
    os_log('E', "timeout after %u us waiting for the flash controller (cycle in progress): "
           "HSFSTS %04x", PCH2_FLASH_CYCLE_TIMEOUT, st);
    return E1K_ERR_TIMEOUT;
}

/* e1000_flash_cycle_ich8lan (step 4): go, then wait for FLCDONE */
static int cycle(struct e1k_hw *hw, u16 *st)
{
    u16 ctl = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFCTL);
    u32 i = 0;

    os_flash_wr16(hw, PCH2_FLASH_HSFCTL, ctl | PCH2_HSFCTL_FLCGO);
    do {
        *st = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFSTS);
        if (*st & PCH2_HSFSTS_FLCDONE)
            break;
        os_udelay(1);
    } while (i++ < PCH2_FLASH_CYCLE_TIMEOUT);
    if ((*st & PCH2_HSFSTS_FLCDONE) && !(*st & PCH2_HSFSTS_FLCERR))
        return E1K_OK;
    return E1K_ERR_NVM;
}

/* e1000_read_flash_data_ich8lan: one read cycle of 1 or 2 bytes at a byte
 * offset into the GbE region, repeated on FLCERR */
static int read_flash(struct e1k_hw *hw, u32 offset, unsigned size, u16 *data)
{
    u32 addr;
    u16 ctl, st = 0;
    unsigned count = 0;
    int r = E1K_ERR_NVM;

    if (size < 1 || size > 2 || offset > PCH2_FLASH_LINEAR_ADDR_MASK)
        return E1K_ERR_PARAM;
    addr = (offset & PCH2_FLASH_LINEAR_ADDR_MASK) + hw->pch2.flash_base;
    do {
        os_udelay(1);
        r = cycle_init(hw);
        if (r != E1K_OK)
            break;
        ctl = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFCTL);
        ctl &= (u16)~(PCH2_HSFCTL_FLDBCOUNT_MASK | PCH2_HSFCTL_FLCYCLE_MASK);
        ctl |= (u16)((size - 1) << PCH2_HSFCTL_FLDBCOUNT_SHIFT) | PCH2_HSFCTL_FLCYCLE_READ;
        os_flash_wr16(hw, PCH2_FLASH_HSFCTL, ctl);
        os_flash_wr32(hw, PCH2_FLASH_FADDR, addr);
        r = cycle(hw, &st);
        if (r == E1K_OK) {
            u32 v = os_flash_rd32(hw, PCH2_FLASH_FDATA0);
            *data = (u16)(size == 1 ? (v & 0xFF) : (v & 0xFFFF));
            return E1K_OK;
        }
        st = (u16)os_flash_rd16(hw, PCH2_FLASH_HSFSTS);
        if (st & PCH2_HSFSTS_FLCERR)
            continue; /* the error is cleared by the next cycle_init */
        if (!(st & PCH2_HSFSTS_FLCDONE)) {
            os_log('E', "timeout after %u us waiting for the flash cycle at %06x: HSFSTS %04x",
                   PCH2_FLASH_CYCLE_TIMEOUT, addr, st);
            return E1K_ERR_TIMEOUT;
        }
    } while (count++ < PCH2_FLASH_CYCLE_REPEAT);
    os_log('E', "flash read at %06x failed after %u tries: HSFSTS %04x HSFCTL %04x", addr,
           count, os_flash_rd16(hw, PCH2_FLASH_HSFSTS), os_flash_rd16(hw, PCH2_FLASH_HSFCTL));
    return r != E1K_OK ? r : E1K_ERR_NVM;
}

/* e1000_valid_nvm_bank_detect_ich8lan, default branch (section 6.2): the
 * high byte of word 0x13 has 10b in bits 7:6 in a valid bank */
int pch2_nvm_bank(struct e1k_hw *hw, u32 *bank)
{
    u32 off = PCH2_NVM_SIG_WORD * 2 + 1;
    u16 sig0 = 0, sig1 = 0;
    int r;

    *bank = 0;
    r = read_flash(hw, off, 1, &sig0);
    if (r != E1K_OK)
        return r;
    if ((sig0 & PCH2_NVM_VALID_SIG_MASK) == PCH2_NVM_SIG_VALUE)
        return E1K_OK;
    r = read_flash(hw, off + hw->pch2.bank_words * 2, 1, &sig1);
    if (r != E1K_OK)
        return r;
    if ((sig1 & PCH2_NVM_VALID_SIG_MASK) == PCH2_NVM_SIG_VALUE) {
        *bank = 1;
        return E1K_OK;
    }
    os_log('E', "no valid NVM bank: signature bytes %02x (bank 0), %02x (bank 1)", sig0, sig1);
    return E1K_ERR_NVM;
}

/* e1000_read_nvm_ich8lan: n words from word on, from the valid bank (bank
 * 0 when none is) */
int pch2_nvm_read(struct e1k_hw *hw, unsigned word, unsigned n, u16 *data)
{
    u32 bank = 0, base;
    unsigned i;
    int r;

    if (word >= PCH2_NVM_WORDS || n == 0 || n > PCH2_NVM_WORDS - word) {
        os_log('E', "NVM read of %u words at %u out of range", n, word);
        return E1K_ERR_PARAM;
    }
    if (pch2_nvm_bank(hw, &bank) != E1K_OK) {
        os_log('W', "NVM: no valid bank detected, reading bank 0");
        bank = 0;
    }
    base = bank ? hw->pch2.bank_words : 0;
    for (i = 0; i < n; i++) {
        r = read_flash(hw, (base + word + i) * 2, 2, &data[i]);
        if (r != E1K_OK) {
            os_log('E', "NVM read of word %u (bank %u) failed (%d)", word + i, bank, r);
            return r;
        }
    }
    return E1K_OK;
}

/* e1000_validate_nvm_checksum_ich8lan, read only (section 6.6): where the
 * references set word 0x19 bit 6 and rewrite the checksum, this driver
 * logs; a bad sum is logged and the driver goes on with RAL0/RAH0 */
void pch2_nvm_check(struct e1k_hw *hw)
{
    u16 w[PCH2_NVM_CHECKSUM_REG + 1];
    u16 sum = 0;
    unsigned i;

    for (i = 0; i <= PCH2_NVM_CHECKSUM_REG; i++)
        w[i] = 0;
    if (pch2_nvm_read(hw, 0, PCH2_NVM_CHECKSUM_REG + 1, w) != E1K_OK) {
        os_log('W', "NVM checksum not checked: the words could not be read");
        return;
    }
    if (!(w[PCH2_NVM_FUTURE_INIT_WORD1] & PCH2_NVM_FUTURE_INIT_WORD1_VALID_CSUM))
        os_log('W', "NVM word 0x19 = %04x: checksum-valid bit 6 clear (Intel's code would "
               "rewrite the NVM; this driver never writes it)", w[PCH2_NVM_FUTURE_INIT_WORD1]);
    for (i = 0; i <= PCH2_NVM_CHECKSUM_REG; i++)
        sum = (u16)(sum + w[i]);
    if (sum != PCH2_NVM_SUM)
        os_log('W', "NVM checksum %04x, expected %04x; going on with RAL0/RAH0", sum,
               PCH2_NVM_SUM);
    else
        os_log('D', "NVM checksum %04x good", sum);
}
