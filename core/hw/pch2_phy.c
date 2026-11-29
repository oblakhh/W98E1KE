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
 * pch2_phy.c - the 82579's PHY: MDIC with the pch2 pause, the HV page
 * addressing, EMI and Kumeran registers, the PHY power-on flow with the
 * LANPHYPC toggle, the PHY ID, the PHY reset and what follows it, and the
 * 82579 workarounds (docs/hw/pch2.md sections 4, 5 and 10; core/design.md
 * "pch2").
 *
 * Ported from FreeBSD sys/dev/e1000/e1000_phy.c and e1000_ich8lan.c
 * (Intel's BSD-3 shared code): e1000_read_phy_reg_mdic,
 * e1000_write_phy_reg_mdic, __e1000_read_phy_reg_hv,
 * __e1000_write_phy_reg_hv, __e1000_access_emi_reg_locked,
 * __e1000_read_kmrn_reg, __e1000_write_kmrn_reg,
 * e1000_phy_is_accessible_pchlan, e1000_toggle_lanphypc_pch_lpt,
 * e1000_init_phy_workarounds_pchlan, e1000_get_phy_id,
 * e1000_set_mdio_slow_mode_hv, e1000_phy_hw_reset_generic,
 * e1000_post_phy_reset_ich8lan, e1000_lv_phy_workarounds_ich8lan,
 * e1000_sw_lcd_config_ich8lan, e1000_write_smbus_addr,
 * e1000_oem_bits_config_ich8lan, e1000_lv_jumbo_workaround_ich8lan,
 * e1000_set_eee_pchlan, e1000_k1_workaround_lv and the pch2 part of
 * e1000_check_for_copper_link_ich8lan.
 */
#include "pch2.h"
#include "../os.h"

/* ---- MDIC (docs/hw/pch2.md section 4.1) ------------------------------------ */

/* e1k_phy_read/write poll READY (1,920 x 50 us) and log; the pch2 waits
 * another 100 us after every transaction, a failed one included ("to avoid
 * reading duplicate data in the next one") */
#define PCH2_MDIC_PAUSE_US 100

static int mdic_rd(struct e1k_hw *hw, unsigned addr, unsigned reg, u16 *val)
{
    int r = e1k_phy_read(hw, addr, reg, val);

    os_udelay(PCH2_MDIC_PAUSE_US);
    return r;
}

static int mdic_wr(struct e1k_hw *hw, unsigned addr, unsigned reg, u16 val)
{
    int r = e1k_phy_write(hw, addr, reg, val);

    os_udelay(PCH2_MDIC_PAUSE_US);
    return r;
}

/* ---- HV page addressing (section 4.2) --------------------------------------- */

/* e1000_get_phy_addr_for_hv_page and the page select of
 * __e1000_read_phy_reg_hv: pages 768 and up at PHY address 1 (page 768 is
 * selected as page 0), everything below at PHY address 2; for registers
 * above 15 the page is written to register 31 at PHY address 1 first
 * (e1000_set_page_igp). The wake-up page 800 and the debug pages 1-767
 * have their own procedures, which standard frames without wake-up never
 * need: refused. */
static int hv_page_supported(unsigned page)
{
    return page != PCH2_BM_WUC_PAGE && !(page > 0 && page < PCH2_HV_INTC_FC_PAGE_START);
}

static int hv_page(struct e1k_hw *hw, u32 reg, unsigned *addr)
{
    unsigned page = PCH2_PHY_PAGE(reg), num = PCH2_PHY_NUM(reg);

    if (!hw->pch2.flag_held) {
        os_log('E', "PHY %u.%u accessed without the software flag (a bug in core/hw/pch2*.c)",
               page, num);
        return E1K_ERR_PARAM;
    }
    if (!hv_page_supported(page)) {
        os_log('E', "PHY page %u is not supported by this driver", page);
        return E1K_ERR_PARAM;
    }
    *addr = page >= PCH2_HV_INTC_FC_PAGE_START ? PCH2_PHY_ADDR_PORT : PCH2_PHY_ADDR_PHY;
    if (page == PCH2_HV_INTC_FC_PAGE_START)
        page = 0;
    if (num > PCH2_MAX_MULTI_PAGE_REG)
        return mdic_wr(hw, PCH2_PHY_ADDR_PORT, PCH2_PHY_PAGE_SELECT,
                       (u16)(page << PCH2_PAGE_SHIFT));
    return E1K_OK;
}

int pch2_phy_rd_locked(struct e1k_hw *hw, u32 reg, u16 *val)
{
    unsigned addr = 0;
    int r = hv_page(hw, reg, &addr);

    return r == E1K_OK ? mdic_rd(hw, addr, PCH2_PHY_NUM(reg), val) : r;
}

int pch2_phy_wr_locked(struct e1k_hw *hw, u32 reg, u16 val)
{
    unsigned addr = 0;
    int r = hv_page(hw, reg, &addr);

    return r == E1K_OK ? mdic_wr(hw, addr, PCH2_PHY_NUM(reg), val) : r;
}

int pch2_phy_rd(struct e1k_hw *hw, u32 reg, u16 *val)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_phy_rd_locked(hw, reg, val);
    pch2_swflag_put(hw);
    return r;
}

int pch2_phy_wr(struct e1k_hw *hw, u32 reg, u16 val)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_phy_wr_locked(hw, reg, val);
    pch2_swflag_put(hw);
    return r;
}

/* ---- EMI (section 4.4) and Kumeran (section 4.5) ----------------------------- */

int pch2_emi_rd_locked(struct e1k_hw *hw, u16 addr, u16 *val)
{
    int r = pch2_phy_wr_locked(hw, PCH2_EMI_ADDR, addr);

    return r == E1K_OK ? pch2_phy_rd_locked(hw, PCH2_EMI_DATA, val) : r;
}

int pch2_emi_wr_locked(struct e1k_hw *hw, u16 addr, u16 val)
{
    int r = pch2_phy_wr_locked(hw, PCH2_EMI_ADDR, addr);

    return r == E1K_OK ? pch2_phy_wr_locked(hw, PCH2_EMI_DATA, val) : r;
}

int pch2_kmrn_rd_locked(struct e1k_hw *hw, unsigned offset, u16 *val)
{
    if (!hw->pch2.flag_held) {
        os_log('E', "Kumeran %x read without the software flag", offset);
        return E1K_ERR_PARAM;
    }
    e1k_wr32(hw, PCH2_KMRNCTRLSTA,
            (((u32)offset << PCH2_KMRNCTRLSTA_OFFSET_SHIFT) & PCH2_KMRNCTRLSTA_OFFSET) |
            PCH2_KMRNCTRLSTA_REN);
    (void)os_rd32(hw, E1K_STATUS);
    os_udelay(2);
    *val = (u16)os_rd32(hw, PCH2_KMRNCTRLSTA);
    return E1K_OK;
}

int pch2_kmrn_wr_locked(struct e1k_hw *hw, unsigned offset, u16 val)
{
    if (!hw->pch2.flag_held) {
        os_log('E', "Kumeran %x write without the software flag", offset);
        return E1K_ERR_PARAM;
    }
    e1k_wr32(hw, PCH2_KMRNCTRLSTA,
            (((u32)offset << PCH2_KMRNCTRLSTA_OFFSET_SHIFT) & PCH2_KMRNCTRLSTA_OFFSET) | val);
    (void)os_rd32(hw, E1K_STATUS);
    os_udelay(2);
    return E1K_OK;
}

int pch2_kmrn_rd(struct e1k_hw *hw, unsigned offset, u16 *val)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_kmrn_rd_locked(hw, offset, val);
    pch2_swflag_put(hw);
    return r;
}

int pch2_kmrn_wr(struct e1k_hw *hw, unsigned offset, u16 val)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_kmrn_wr_locked(hw, offset, val);
    pch2_swflag_put(hw);
    return r;
}

/* ---- MDIO slow mode (section 4.6) and the PHY ID (section 5.6) ---------------- */

int pch2_set_mdio_slow_mode(struct e1k_hw *hw)
{
    u16 v = 0;
    int r = pch2_phy_rd(hw, PCH2_HV_KMRN_MODE_CTRL, &v);

    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_HV_KMRN_MODE_CTRL, (u16)(v | PCH2_HV_KMRN_MDIO_SLOW));
    return r;
}

static int phy_id_valid(u32 id)
{
    return id != 0 && id != PCH2_PHY_REVISION_MASK;
}

/* e1000_get_phy_id: two tries, 20 us between the halves; a read error
 * fails, an implausible ID (0, 0xFFFFFFF0) is left in phy_id */
int pch2_get_phy_id(struct e1k_hw *hw)
{
    u16 v = 0;
    u32 id = 0;
    unsigned i;
    int r;

    for (i = 0; i < 2; i++) {
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_ID1), &v);
        if (r != E1K_OK)
            return r;
        id = (u32)v << 16;
        os_udelay(20);
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_ID2), &v);
        if (r != E1K_OK)
            return r;
        id |= v & PCH2_PHY_REVISION_MASK;
        hw->pch2.phy_id = id;
        if (phy_id_valid(id))
            return E1K_OK;
    }
    return E1K_OK;
}

/* ---- PHY power-on (sections 5.1, 5.2, 5.4) ------------------------------------- */

/* e1000_phy_is_accessible_pchlan, flag held. Deviation (core/design.md
 * "pch2"): after the slow-mode retry an implausible ID counts as not
 * accessible, so the LANPHYPC toggle runs. */
static int phy_accessible(struct e1k_hw *hw)
{
    u16 v = 0;
    u32 id = 0;
    unsigned i;
    int r = E1K_OK;

    for (i = 0; i < 2; i++) {
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_ID1), &v);
        if (r != E1K_OK || v == 0xFFFF)
            continue;
        id = (u32)v << 16;
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_ID2), &v);
        if (r != E1K_OK || v == 0xFFFF) {
            id = 0;
            continue;
        }
        id |= v & PCH2_PHY_REVISION_MASK;
        break;
    }
    if (hw->pch2.phy_id) {
        if (hw->pch2.phy_id == id)
            return 1;
    } else if (id) {
        hw->pch2.phy_id = id;
        return 1;
    }
    /* perhaps the PHY needs MDIO slow mode: set it and read the ID again */
    os_log('W', "PHY not accessible (ID %08x); trying MDIO slow mode", id);
    pch2_swflag_put(hw);
    r = pch2_set_mdio_slow_mode(hw);
    if (r == E1K_OK)
        r = pch2_get_phy_id(hw);
    if (pch2_acquire(hw) != E1K_OK)
        r = E1K_ERR_TIMEOUT;
    if (r == E1K_OK && phy_id_valid(hw->pch2.phy_id))
        return 1;
    hw->pch2.phy_id = 0;
    return 0;
}

/* e1000_toggle_lanphypc_pch_lpt for pch2: power-cycles the PHY and brings
 * the MAC-PHY link back from SMBus to PCIe-like mode */
static void toggle_lanphypc(struct e1k_hw *hw)
{
    u32 v = os_rd32(hw, PCH2_FEXTNVM3);

    v = (v & ~PCH2_FEXTNVM3_PHY_CFG_COUNTER_MASK) | PCH2_FEXTNVM3_PHY_CFG_COUNTER_50MSEC;
    e1k_wr32(hw, PCH2_FEXTNVM3, v);
    v = os_rd32(hw, E1K_CTRL);
    v |= E1K_CTRL_LANPHYPC_OVERRIDE;
    v &= ~E1K_CTRL_LANPHYPC_VALUE;
    e1k_wr32(hw, E1K_CTRL, v);
    (void)os_rd32(hw, E1K_STATUS);
    os_msleep(1); /* FreeBSD's 1 ms; Linux holds 10-20 us */
    v &= ~E1K_CTRL_LANPHYPC_OVERRIDE;
    e1k_wr32(hw, E1K_CTRL, v);
    (void)os_rd32(hw, E1K_STATUS);
    os_msleep(50);
    os_log('I', "LANPHYPC toggled: CTRL %08x FEXTNVM3 %08x", os_rd32(hw, E1K_CTRL),
           os_rd32(hw, PCH2_FEXTNVM3));
}

/* e1000_init_phy_workarounds_pchlan for pch2 (section 5.1) */
int pch2_init_phy_workarounds(struct e1k_hw *hw)
{
    u32 fwsm = os_rd32(hw, E1K_FWSM);
    int r;

    /* 2. gate the automatic PHY configuration; 3. no ULP on pch2 */
    pch2_gate_phy_cfg(hw, 1);
    /* 4.-6. with the flag: the PHY accessible, or the LANPHYPC toggle */
    r = pch2_acquire(hw);
    if (r != E1K_OK) {
        os_log('E', "PHY power-on flow: no software flag");
        goto out;
    }
    if (!phy_accessible(hw)) {
        if (pch2_reset_blocked(hw)) {
            os_log('E', "the PHY is not accessible and the LANPHYPC toggle it needs is "
                   "blocked by the ME");
            r = E1K_ERR_PHY;
        } else {
            toggle_lanphypc(hw);
        }
    }
    /* 7. release; the PHY reset unless the ME blocks it */
    if (hw->pch2.flag_held)
        pch2_swflag_put(hw);
    if (r == E1K_OK) {
        if (pch2_reset_blocked(hw)) {
            os_log('W', "PHY reset at start blocked by the ME");
            goto out;
        }
        r = pch2_phy_hw_reset_generic(hw);
        if (r == E1K_OK && pch2_reset_blocked(hw)) {
            os_log('E', "the ME took the PHY after its reset");
            r = E1K_ERR_PHY;
        }
    }
out:
    /* 8. ungate on a non-managed 82579, 10 ms after */
    if (!(fwsm & PCH2_FWSM_FW_VALID)) {
        os_msleep(10);
        pch2_gate_phy_cfg(hw, 0);
    }
    return r;
}

/* ---- PHY reset (section 5.5) ----------------------------------------------------- */

#define PCH2_PHY_RESET_DELAY_US 100   /* reset_delay_us of the pch family */

int pch2_phy_hw_reset_generic(struct e1k_hw *hw)
{
    u32 ctrl;
    int r;

    if (pch2_reset_blocked(hw))
        return E1K_OK;
    r = pch2_acquire(hw);
    if (r != E1K_OK)
        return r;
    ctrl = os_rd32(hw, E1K_CTRL);
    e1k_wr32(hw, E1K_CTRL, ctrl | E1K_CTRL_PHY_RST);
    (void)os_rd32(hw, E1K_STATUS);
    os_udelay(PCH2_PHY_RESET_DELAY_US);
    e1k_wr32(hw, E1K_CTRL, ctrl);
    (void)os_rd32(hw, E1K_STATUS);
    os_udelay(150);
    pch2_swflag_put(hw);
    return pch2_get_cfg_done(hw);
}

/* ---- after every PHY reset (section 5.7) ------------------------------------------ */

/* e1000_lv_phy_workarounds_ich8lan (section 10 items 1, 2) */
static int lv_phy_workarounds(struct e1k_hw *hw)
{
    int r = pch2_set_mdio_slow_mode(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_acquire(hw);
    if (r != E1K_OK)
        return r;
    r = pch2_emi_wr_locked(hw, PCH2_EMI_MSE_THRESHOLD, 0x0034);
    if (r == E1K_OK)
        r = pch2_emi_wr_locked(hw, PCH2_EMI_MSE_LINK_DOWN, 0x0005);
    pch2_swflag_put(hw);
    return r;
}

/* e1000_sw_lcd_config_ich8lan for pch2, with e1000_write_smbus_addr: only
 * when FEXTNVM.SW_CONFIG_ICH8M says the software configures the PHY and
 * EXTCNF_SIZE has an extended configuration region; the region is read
 * from the NVM (read only) and written to the PHY */
static int sw_lcd_config(struct e1k_hw *hw)
{
    u32 ext, size, base, strap, reg;
    u16 data = 0, addr = 0, page = 0, v = 0;
    unsigned i, word;
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    if (!(os_rd32(hw, E1K_FEXTNVM) & PCH2_FEXTNVM_SW_CONFIG_ICH8M))
        goto release;
    ext = os_rd32(hw, E1K_EXTCNF_CTRL);
    size = (os_rd32(hw, PCH2_EXTCNF_SIZE) & PCH2_EXTCNF_SIZE_LENGTH_MASK) >>
           PCH2_EXTCNF_SIZE_LENGTH_SHIFT;
    if (!size)
        goto release;
    base = (ext & PCH2_EXTCNF_CTRL_EXT_CNF_POINTER_MASK) >> PCH2_EXTCNF_CTRL_EXT_CNF_POINTER_SHIFT;

    /* the SMBus address and the LEDs are the software's on pch2 */
    strap = os_rd32(hw, PCH2_STRAP) & PCH2_STRAP_SMBUS_ADDRESS_MASK;
    r = pch2_phy_rd_locked(hw, PCH2_HV_SMB_ADDR, &v);
    if (r != E1K_OK)
        goto release;
    v &= (u16)~PCH2_HV_SMB_ADDR_MASK;
    v |= (u16)(strap >> PCH2_STRAP_SMBUS_ADDRESS_SHIFT);
    v |= PCH2_HV_SMB_ADDR_PEC_EN | PCH2_HV_SMB_ADDR_VALID;
    r = pch2_phy_wr_locked(hw, PCH2_HV_SMB_ADDR, v);
    if (r == E1K_OK)
        r = pch2_phy_wr_locked(hw, PCH2_HV_LED_CONFIG, (u16)os_rd32(hw, PCH2_LEDCTL));
    if (r != E1K_OK)
        goto release;

    /* the extended configuration region: (data, address) word pairs at a
     * dword pointer; address 31 sets the page of the writes that follow */
    word = base << 1;
    os_log('I', "PHY configuration from the NVM: %u entries at word %x", size, word);
    for (i = 0; i < size; i++) {
        r = pch2_nvm_read(hw, word + 2 * i, 1, &data);
        if (r == E1K_OK)
            r = pch2_nvm_read(hw, word + 2 * i + 1, 1, &addr);
        if (r != E1K_OK)
            goto release;
        if (addr == PCH2_PHY_PAGE_SELECT) {
            page = data;
            continue;
        }
        reg = (u32)((addr & 0x1F) | page);
        /* an entry for the wake-up page or a debug page, which the driver
         * does not drive, is skipped, not fatal */
        if (!hv_page_supported(PCH2_PHY_PAGE(reg))) {
            os_log('W', "PHY configuration from the NVM: entry %u (PHY %u.%u = %04x) on an "
                   "unsupported page, skipped", i, PCH2_PHY_PAGE(reg), PCH2_PHY_NUM(reg), data);
            continue;
        }
        r = pch2_phy_wr_locked(hw, reg, data);
        if (r != E1K_OK)
            goto release;
    }
release:
    pch2_swflag_put(hw);
    return r;
}

/* e1000_oem_bits_config_ich8lan for D0: LPLU and gigabit disable from
 * PHY_CTRL into the OEM bits, autonegotiation restarted to take them */
static int oem_bits_d0(struct e1k_hw *hw)
{
    u32 phy_ctrl;
    u16 oem = 0;
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    if (!(os_rd32(hw, E1K_FEXTNVM) & PCH2_FEXTNVM_SW_CONFIG_ICH8M))
        goto release;
    phy_ctrl = os_rd32(hw, E1K_PHY_CTRL);
    r = pch2_phy_rd_locked(hw, PCH2_HV_OEM_BITS, &oem);
    if (r != E1K_OK)
        goto release;
    oem &= (u16)~(PCH2_HV_OEM_BITS_GBE_DIS | PCH2_HV_OEM_BITS_LPLU);
    if (phy_ctrl & PCH2_PHY_CTRL_GBE_DISABLE)
        oem |= PCH2_HV_OEM_BITS_GBE_DIS;
    if (phy_ctrl & PCH2_PHY_CTRL_D0A_LPLU)
        oem |= PCH2_HV_OEM_BITS_LPLU;
    if (!pch2_reset_blocked(hw))
        oem |= PCH2_HV_OEM_BITS_RESTART_AN;
    r = pch2_phy_wr_locked(hw, PCH2_HV_OEM_BITS, oem);
release:
    pch2_swflag_put(hw);
    return r;
}

int pch2_post_phy_reset(struct e1k_hw *hw)
{
    u16 v = 0;
    int r, r2;

    /* 1. nothing while the ME owns the PHY; 2. 10 ms to settle */
    if (pch2_reset_blocked(hw))
        return E1K_OK;
    os_msleep(10);
    /* 3. MDIO slow mode, MSE threshold and link drop */
    r = lv_phy_workarounds(hw);
    if (r != E1K_OK)
        return r;
    /* 4. no host wake-up */
    r = pch2_phy_rd(hw, PCH2_BM_PORT_GEN_CFG, &v);
    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_BM_PORT_GEN_CFG, (u16)(v & ~PCH2_BM_WUC_HOST_WU_BIT));
    if (r != E1K_OK)
        return r;
    /* 5. the PHY configuration from the NVM; 6. the OEM bits */
    r = sw_lcd_config(hw);
    if (r != E1K_OK)
        return r;
    r = oem_bits_d0(hw);
    /* 7. ungate on a non-managed 82579; the LPI update timer 200 us */
    if (!pch2_fw_valid(hw)) {
        os_msleep(10);
        pch2_gate_phy_cfg(hw, 0);
    }
    r2 = pch2_acquire(hw);
    if (r2 != E1K_OK)
        return r2;
    r2 = pch2_emi_wr_locked(hw, PCH2_EMI_LPI_UPDATE_TIMER, 0x1387);
    pch2_swflag_put(hw);
    return r != E1K_OK ? r : r2;
}

/* ---- the 82579 workarounds (section 10) ---------------------------------------------- */

/* read, change, write one PHY register, flag per access as the shared code */
static int phy_rmw(struct e1k_hw *hw, u32 reg, u16 clear, u16 set)
{
    u16 v = 0;
    int r = pch2_phy_rd(hw, reg, &v);

    if (r == E1K_OK)
        r = pch2_phy_wr(hw, reg, (u16)((v & ~clear) | set));
    return r;
}

static int kmrn_rmw(struct e1k_hw *hw, unsigned offset, u16 clear, u16 set)
{
    u16 v = 0;
    int r = pch2_kmrn_rd(hw, offset, &v);

    if (r == E1K_OK)
        r = pch2_kmrn_wr(hw, offset, (u16)((v & ~clear) | set));
    return r;
}

/* e1000_lv_jumbo_workaround_ich8lan(false), item 7: the receive path off,
 * the MAC and PHY registers back to their hardware defaults (RCTL.SECRC
 * cleared among them: the driver's RCTL write must follow, section 9),
 * the receive path on */
int pch2_jumbo_workaround_off(struct e1k_hw *hw)
{
    u16 dft = 0;
    int r;

    (void)pch2_phy_rd(hw, PCH2_I82579_DFT_CTRL, &dft);
    r = pch2_phy_wr(hw, PCH2_I82579_DFT_CTRL, (u16)(dft | (1u << 14)));
    if (r != E1K_OK)
        return r;
    e1k_wr32(hw, PCH2_FFLT_DBG, os_rd32(hw, PCH2_FFLT_DBG) & ~(0xFu << 14));
    e1k_wr32(hw, E1K_RCTL, os_rd32(hw, E1K_RCTL) & ~E1K_RCTL_SECRC);
    r = kmrn_rmw(hw, PCH2_KMRN_CTRL_OFFSET, 1u << 0, 0);
    if (r == E1K_OK)
        r = kmrn_rmw(hw, PCH2_KMRN_HD_CTRL, 0xFu << 8, 0xBu << 8);
    if (r == E1K_OK)
        r = phy_rmw(hw, PCH2_PHY_769_23, 0x7Fu << 5, 0);
    if (r == E1K_OK)
        r = phy_rmw(hw, PCH2_HV_KMRN_MODE_CTRL, 0, 1u << 13);
    if (r == E1K_OK)
        r = phy_rmw(hw, PCH2_PHY_776_20, 0x3FFu << 2, 0x8u << 2);
    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_PHY_776_23, 0x7E00);
    if (r == E1K_OK)
        r = phy_rmw(hw, PCH2_HV_PM_CTRL, 1u << 10, 0);
    if (r != E1K_OK)
        return r;
    return pch2_phy_wr(hw, PCH2_I82579_DFT_CTRL, (u16)(dft & ~(1u << 14)));
}

/* e1000_set_eee_pchlan with EEE disabled, item 6: both LPI enables
 * cleared, the 100 Mb/s PLL shut-down in LPI off, the "LPI received" bits
 * read away; flag held */
int pch2_eee_off_locked(struct e1k_hw *hw)
{
    u16 lpi = 0, v = 0;
    int r = pch2_phy_rd_locked(hw, PCH2_I82579_LPI_CTRL, &lpi);

    if (r != E1K_OK)
        return r;
    lpi &= (u16)~PCH2_I82579_LPI_CTRL_ENABLE_MASK;
    r = pch2_emi_rd_locked(hw, PCH2_EMI_LPI_PLL_SHUT, &v);
    if (r == E1K_OK)
        r = pch2_emi_wr_locked(hw, PCH2_EMI_LPI_PLL_SHUT, (u16)(v & ~PCH2_EMI_LPI_100_PLL_SHUT));
    if (r == E1K_OK)
        r = pch2_emi_rd_locked(hw, PCH2_EMI_EEE_PCS_STATUS, &v);
    if (r == E1K_OK)
        r = pch2_phy_wr_locked(hw, PCH2_I82579_LPI_CTRL, lpi);
    return r;
}

/* item 4 (e1000_k1_workaround_lv) for a known speed: K1 off at 1000 and
 * 100 Mb/s, the K1 beacon at 16 us at 10; 770.17 as it is afterwards in
 * *pm_ctrl (for the log); flag held */
int pch2_k1_for_speed_locked(struct e1k_hw *hw, unsigned speed, u16 *pm_ctrl)
{
    u16 v = 0;
    int r;

    if (speed < 100) {
        u32 f = os_rd32(hw, E1K_FEXTNVM4);
        f = (f & ~PCH2_FEXTNVM4_BEACON_DURATION_MASK) | PCH2_FEXTNVM4_BEACON_DURATION_16USEC;
        e1k_wr32(hw, E1K_FEXTNVM4, f);
        return pch2_phy_rd_locked(hw, PCH2_HV_PM_CTRL, pm_ctrl);
    }
    r = pch2_phy_rd_locked(hw, PCH2_HV_PM_CTRL, &v);
    v &= (u16)~PCH2_HV_PM_CTRL_K1_ENABLE;
    if (r == E1K_OK)
        r = pch2_phy_wr_locked(hw, PCH2_HV_PM_CTRL, v);
    *pm_ctrl = v;
    return r;
}

/* The link-up work of e1000_check_for_copper_link_ich8lan for pch2
 * (section 11 steps 3 and 6; section 10 items 4, 5, 9), then EEE off
 * again; speed and duplex from STATUS (hw->link); flag held.
 * Deviation (core/design.md "pch2"): item 4 goes by the link's speed in
 * STATUS whenever the link is up. The references gate it on 0.26 showing
 * link and autonegotiation complete, which a forced link and a link by
 * parallel detection (partner forced) never show, so there they leave K1
 * on at 100 Mb/s, the "packet drop at 1G/100" state: a Q77 board passed
 * no traffic at all at 100 half by parallel detection with 0.26 0940. */
/* A link by parallel detection (autonegotiating, the partner forced:
 * 0.26 with link, without autonegotiation complete) is half duplex at the
 * speed of 0.26 (IEEE 802.3 clause 28). If the MAC's STATUS shows another
 * speed or full duplex, the MAC is forced to the PHY's speed and half
 * duplex (CTRL.FRCSPD, FRCDPX, as the forced set-up writes them) and
 * hw->link corrected; link_change undoes it at link down. On a Q77 board
 * the MAC showed 10 half (STATUS 40080002) with 0.26 0940 (100, link, no
 * autonegotiation complete) and passed nothing. Our own code: neither
 * reference touches the MAC's speed while autonegotiating (core/design.md
 * section 10). */
static void mac_to_phy_speed(struct e1k_hw *hw, u16 st)
{
    unsigned speed = (st & PCH2_HV_M_STATUS_SPEED_1000) ? 1000 :
                     (st & PCH2_HV_M_STATUS_SPEED_100) ? 100 : 10;
    u32 ctrl;

    if ((st & (PCH2_HV_M_STATUS_LINK_UP | PCH2_HV_M_STATUS_AUTONEG_COMPLETE)) !=
        PCH2_HV_M_STATUS_LINK_UP || speed == 1000)
        return;
    if (speed == hw->link.speed && !hw->link.full_duplex)
        return;
    ctrl = os_rd32(hw, E1K_CTRL);
    ctrl |= E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX;
    ctrl &= ~(E1K_CTRL_SPD_SEL | E1K_CTRL_ASDE | E1K_CTRL_FD);
    if (speed == 100)
        ctrl |= E1K_CTRL_SPD_100;
    e1k_wr32(hw, E1K_CTRL, ctrl);
    hw->pch2.mac_forced = 1;
    os_log('W', "parallel detection: the MAC shows %u Mbit/s %s duplex, the PHY runs %u half "
           "(HV_M_STATUS %04x); the MAC forced to the PHY's: CTRL %08x, STATUS %08x",
           hw->link.speed, hw->link.full_duplex ? "full" : "half", speed, st, ctrl,
           os_rd32(hw, E1K_STATUS));
    hw->link.speed = speed;
    hw->link.full_duplex = 0;
}

int pch2_link_up_work_locked(struct e1k_hw *hw)
{
    int ten_half;
    int forced = E1K_LINK_FORCED(hw);
    u32 tipg;
    u16 st = 0, v = 0, pm = 0, bmcr = 0, bmsr = 0;
    int r;

    /* the PHY's view first: autonegotiating, the MAC follows the PHY
     * after a link by parallel detection */
    r = pch2_phy_rd_locked(hw, PCH2_HV_M_STATUS, &st);
    if (r != E1K_OK)
        return r;
    if (!forced)
        mac_to_phy_speed(hw, st);
    ten_half = hw->link.speed == 10 && !hw->link.full_duplex;

    /* item 5: IPG and receive latency at 10 Mb/s half duplex */
    tipg = os_rd32(hw, E1K_TIPG) & ~PCH2_TIPG_IPGT_MASK;
    tipg |= ten_half ? 0xFFu : 0x08u;
    e1k_wr32(hw, E1K_TIPG, tipg);
    r = pch2_emi_wr_locked(hw, PCH2_EMI_RX_CONFIG, ten_half ? 0 : 1);
    if (r != E1K_OK)
        return r;

    /* item 4 by the link's speed */
    r = pch2_k1_for_speed_locked(hw, hw->link.speed, &pm);
    if (r != E1K_OK)
        return r;

    /* item 9: preambles removed in half duplex */
    r = pch2_phy_rd_locked(hw, PCH2_HV_KMRN_FIFO_CTRLSTA, &v);
    if (r != E1K_OK)
        return r;
    v &= (u16)~PCH2_HV_KMRN_FIFO_PREAMBLE_MASK;
    if (!hw->link.full_duplex)
        v |= 1u << PCH2_HV_KMRN_FIFO_PREAMBLE_SHIFT;
    r = pch2_phy_wr_locked(hw, PCH2_HV_KMRN_FIFO_CTRLSTA, v);
    if (r != E1K_OK)
        return r;

    /* item 6: EEE stays off */
    r = pch2_eee_off_locked(hw);
    if (!forced) {
        if (st & PCH2_HV_M_STATUS_AUTONEG_COMPLETE)
            os_log('D', "link-up work: %u Mbit/s %s, HV_M_STATUS %04x, 770.17 %04x (K1 %s), "
                   "TIPG %08x", hw->link.speed, hw->link.full_duplex ? "full" : "half", st,
                   pm, (pm & PCH2_HV_PM_CTRL_K1_ENABLE) ? "on" : "off", tipg);
        else
            os_log('I', "link-up work, %u Mbit/s %s without autonegotiation complete "
                   "(parallel detection: the partner is forced): HV_M_STATUS %04x, "
                   "770.17 %04x (K1 %s), TIPG %08x", hw->link.speed,
                   hw->link.full_duplex ? "full" : "half", st, pm,
                   (pm & PCH2_HV_PM_CTRL_K1_ENABLE) ? "on" : "off", tipg);
        return r;
    }
    /* forced: what the PHY runs, for the log (the partner's duplex is not
     * visible: parallel detection gives it half duplex) */
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &bmcr);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_STATUS_REG), &bmsr);
    os_log('I', "link-up work, forced %u Mbit/s %s: PHY 0.0 %04x 0.1 %04x 0.26 %04x, "
           "770.17 %04x (K1 %s), TIPG %08x", hw->link.speed,
           hw->link.full_duplex ? "full" : "half", bmcr, bmsr, st, pm,
           (pm & PCH2_HV_PM_CTRL_K1_ENABLE) ? "on" : "off", tipg);
    return r;
}
