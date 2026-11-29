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
 * pch2.h - the 82579 (pch2) family's registers and the functions its three
 * files share (core/design.md "pch2"). The register values come from
 * Intel's shared code (FreeBSD sys/dev/e1000: e1000_ich8lan.h,
 * e1000_defines.h, e1000_regs.h, e1000_phy.h); their meaning is in
 * docs/hw/pch2.md section 15. Only core/hw/pch2*.c and the host tests
 * include this file.
 */
#ifndef E1K_HW_PCH2_H
#define E1K_HW_PCH2_H

#include "../e1k.h"

/* ---- MAC registers (BAR0) beyond core/regs.h ---------------------------- */

#define PCH2_STRAP              0x0000C  /* read-only; 23:17 SMBus address */
#define PCH2_KMRNCTRLSTA        0x00034
#define PCH2_FEXTNVM3           0x0003C
#define PCH2_LEDCTL             0x00E00
#define PCH2_EXTCNF_SIZE        0x00F08
#define PCH2_KABGTXD            E1K_KABGTXD
#define PCH2_TARC1              0x03940
#define PCH2_SHRAL(n)           (0x05438 + 8 * (n))
#define PCH2_SHRAH(n)           (0x0543C + 8 * (n))
#define PCH2_SHRA_ENTRIES       4        /* RAR[1-6] belong to the ME */
#define PCH2_WUC                0x05800
#define PCH2_WUFC               0x05808
#define PCH2_FFLT_DBG           0x05F04
#define PCH2_FCRTV_PCH          0x05F40
#define PCH2_MTA_REGS           32       /* e1000_init_mac_params_ich8lan */

/* CTRL_EXT */
#define PCH2_CTRL_EXT_RO_DIS    (1u << 17)
#define PCH2_CTRL_EXT_PHYPDEN   (1u << 20)
#define PCH2_CTRL_EXT_BIT22     (1u << 22)

/* STATUS */
#define PCH2_STATUS_LAN_INIT_DONE (1u << 9)
#define PCH2_STATUS_PHYRA       (1u << 10)

/* EXTCNF_CTRL, EXTCNF_SIZE */
#define PCH2_EXTCNF_CTRL_SWFLAG E1K_EXTCNF_CTRL_SWFLAG
#define PCH2_EXTCNF_CTRL_GATE_PHY_CFG E1K_EXTCNF_CTRL_GATE_PHY_CFG
#define PCH2_EXTCNF_CTRL_EXT_CNF_POINTER_MASK  0x0FFF0000u
#define PCH2_EXTCNF_CTRL_EXT_CNF_POINTER_SHIFT 16
#define PCH2_EXTCNF_SIZE_LENGTH_MASK  0x00FF0000u
#define PCH2_EXTCNF_SIZE_LENGTH_SHIFT 16

/* FWSM (docs/hw/pch2.md section 3.2) */
#define PCH2_FWSM_RSPCIPHY      E1K_FWSM_RSPCIPHY
#define PCH2_FWSM_FW_VALID      E1K_FWSM_FW_VALID

/* FEXTNVM, FEXTNVM3, FEXTNVM4 */
#define PCH2_FEXTNVM_SW_CONFIG_ICH8M  (1u << 27)
#define PCH2_FEXTNVM3_PHY_CFG_COUNTER_MASK  0x0C000000u
#define PCH2_FEXTNVM3_PHY_CFG_COUNTER_50MSEC 0x08000000u
#define PCH2_FEXTNVM4_BEACON_DURATION_MASK   0x7u
#define PCH2_FEXTNVM4_BEACON_DURATION_16USEC 0x3u

/* PHY_CTRL */
#define PCH2_PHY_CTRL_D0A_LPLU  (1u << 1)
#define PCH2_PHY_CTRL_GBE_DISABLE (1u << 6)

/* STRAP */
#define PCH2_STRAP_SMBUS_ADDRESS_MASK  0x00FE0000u
#define PCH2_STRAP_SMBUS_ADDRESS_SHIFT 17

/* KABGTXD */
#define PCH2_KABGTXD_BGSQLBIAS  0x00050000u

/* RFCTL: the NFS filter erratum */
#define PCH2_RFCTL_NFSW_DIS     (1u << 6)
#define PCH2_RFCTL_NFSR_DIS     (1u << 7)

/* TCTL, TIPG, TXDCTL */
#define PCH2_TCTL_MULR          (1u << 28)
#define PCH2_TIPG_IPGT_MASK     0x000003FFu
#define PCH2_TXDCTL_PTHRESH_MASK 0x0000003Fu
#define PCH2_TXDCTL_MAX_TX_DESC_PREFETCH 0x0100001Fu /* GRAN, PTHRESH 31 */

/* GCR: e1000_set_pcie_no_snoop_generic with ~PCIE_NO_SNOOP_ALL */
#define PCH2_PCIE_NO_SNOOP_ALL  0x0000003Fu

/* the receive packet buffer: 26 KiB (FreeBSD if_em.c em_reset,
 * E1000_PBA_26K) */
#define PCH2_PBA_26K            26u

/* flow control values the ICH/PCH code writes (docs/hw/pch2.md 8.1) */
#define PCH2_FC_PAUSE_TIME      0xFFFFu
#define PCH2_FC_REFRESH_TIME    0xFFFFu

/* VLAN ethertype (e1000e_reset) */
#define PCH2_VET_8100           0x8100u

/* ---- Kumeran (KMRNCTRLSTA, docs/hw/pch2.md section 4.5) ------------------ */

#define PCH2_KMRNCTRLSTA_OFFSET 0x001F0000u
#define PCH2_KMRNCTRLSTA_OFFSET_SHIFT 16
#define PCH2_KMRNCTRLSTA_REN    0x00200000u
#define PCH2_KMRN_CTRL_OFFSET   0x1
#define PCH2_KMRN_TIMEOUTS      0x4
#define PCH2_KMRN_INBAND_PARAM  0x9
#define PCH2_KMRN_HD_CTRL       0x10

/* ---- flash registers (BAR1, docs/hw/pch2.md sections 6.3, 15.2) --------- */

#define PCH2_FLASH_GFPREG       0x0000
#define PCH2_FLASH_HSFSTS       0x0004   /* 16 bits */
#define PCH2_FLASH_HSFCTL       0x0006   /* 16 bits */
#define PCH2_FLASH_FADDR        0x0008
#define PCH2_FLASH_FDATA0       0x0010

#define PCH2_HSFSTS_FLCDONE     0x0001u
#define PCH2_HSFSTS_FLCERR      0x0002u
#define PCH2_HSFSTS_DAEL        0x0004u
#define PCH2_HSFSTS_FLCINPROG   0x0020u
#define PCH2_HSFSTS_FLDESVALID  0x4000u
#define PCH2_HSFCTL_FLCGO       0x0001u
#define PCH2_HSFCTL_FLCYCLE_MASK 0x0006u /* 0 read, 2 write, 3 erase */
#define PCH2_HSFCTL_FLCYCLE_READ 0x0000u
#define PCH2_HSFCTL_FLDBCOUNT_SHIFT 8
#define PCH2_HSFCTL_FLDBCOUNT_MASK  0x0300u

#define PCH2_FLASH_LINEAR_ADDR_MASK 0x00FFFFFFu
#define PCH2_FLASH_GFPREG_BASE_MASK 0x1FFFu
#define PCH2_FLASH_SECTOR_SHIFT 12
#define PCH2_FLASH_CYCLE_TIMEOUT 10000000u /* polls of 1 us */
#define PCH2_FLASH_CYCLE_REPEAT 10

/* the NVM: 2048 words of shadow RAM, the bank signature, the checksum */
#define PCH2_NVM_WORDS          2048u
#define PCH2_NVM_SIG_WORD       0x13
#define PCH2_NVM_VALID_SIG_MASK 0xC0u
#define PCH2_NVM_SIG_VALUE      0x80u
#define PCH2_NVM_FUTURE_INIT_WORD1 0x19
#define PCH2_NVM_FUTURE_INIT_WORD1_VALID_CSUM 0x0040u
#define PCH2_NVM_CHECKSUM_REG   0x3F
#define PCH2_NVM_SUM            0xBABAu

/* ---- PHY registers ("page.register", docs/hw/pch2.md section 15.3) ------ */

/* Intel's PHY_REG(page, reg): page in bits 15:5, register in 4:0 */
#define PCH2_PHY_REG(page, reg) ((((u32)(page)) << 5) | ((reg) & 0x1Fu))
#define PCH2_PHY_PAGE(r)        ((r) >> 5)
#define PCH2_PHY_NUM(r)         ((r) & 0x1Fu)

#define PCH2_PHY_ADDR_PORT      1        /* pages 768 and up, the page select */
#define PCH2_PHY_ADDR_PHY       2        /* page 0 (the IEEE registers) and 1-767 */
#define PCH2_PHY_PAGE_SELECT    0x1F     /* IGP01E1000_PHY_PAGE_SELECT */
#define PCH2_PAGE_SHIFT         5        /* IGP_PAGE_SHIFT */
#define PCH2_MAX_MULTI_PAGE_REG 0xF
#define PCH2_HV_INTC_FC_PAGE_START 768
#define PCH2_BM_WUC_PAGE        800
#define PCH2_PORT_CTRL_PAGE     769

#define PCH2_PHY_ID_82579       0x01540090u /* I82579_E_PHY_ID */
#define PCH2_PHY_REVISION_MASK  0xFFFFFFF0u

#define PCH2_EMI_ADDR           PCH2_PHY_REG(0, 16)
#define PCH2_EMI_DATA           PCH2_PHY_REG(0, 17)
#define PCH2_I82577_PHY_CTRL_2  PCH2_PHY_REG(0, 18)
#define PCH2_I82577_CFG_REG     PCH2_PHY_REG(0, 22)
#define PCH2_HV_M_STATUS        PCH2_PHY_REG(0, 26)
#define PCH2_HV_OEM_BITS        PCH2_PHY_REG(768, 25)
#define PCH2_HV_SMB_ADDR        PCH2_PHY_REG(768, 26)
#define PCH2_HV_LED_CONFIG      PCH2_PHY_REG(768, 30)
#define PCH2_HV_KMRN_MODE_CTRL  PCH2_PHY_REG(769, 16)
#define PCH2_BM_PORT_GEN_CFG    PCH2_PHY_REG(769, 17)
#define PCH2_I82579_DFT_CTRL    PCH2_PHY_REG(769, 20)
#define PCH2_PHY_769_23         PCH2_PHY_REG(769, 23)
#define PCH2_PORT_CTRL_27       PCH2_PHY_REG(769, 27) /* flow control pause time */
#define PCH2_HV_KMRN_FIFO_CTRLSTA PCH2_PHY_REG(770, 16)
#define PCH2_HV_PM_CTRL         PCH2_PHY_REG(770, 17)
#define PCH2_I82579_LPI_CTRL    PCH2_PHY_REG(772, 20)
#define PCH2_PHY_776_20         PCH2_PHY_REG(776, 20)
#define PCH2_PHY_776_23         PCH2_PHY_REG(776, 23)

#define PCH2_I82577_CFG_ASSERT_CRS_ON_TX (1u << 15)
#define PCH2_I82577_CFG_ENABLE_DOWNSHIFT (3u << 10)
#define PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK 0x0600u
#define PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX 0x0400u
#define PCH2_I82577_PHY_CTRL2_MANUAL_MDIX   0x0200u /* with AUTO clear: 1 MDI-X, 0 MDI */
#define PCH2_I82577_PHY_STATUS2_MDIX 0x0800u /* 0.26: the PHY runs MDI-X */
#define PCH2_HV_M_STATUS_AUTONEG_COMPLETE 0x1000u
#define PCH2_HV_M_STATUS_SPEED_1000 0x0200u
#define PCH2_HV_M_STATUS_SPEED_100  0x0100u
#define PCH2_HV_M_STATUS_LINK_UP    0x0040u
#define PCH2_HV_OEM_BITS_LPLU       0x0004u
#define PCH2_HV_OEM_BITS_GBE_DIS    0x0040u
#define PCH2_HV_OEM_BITS_RESTART_AN 0x0400u
#define PCH2_HV_SMB_ADDR_MASK       0x007Fu
#define PCH2_HV_SMB_ADDR_VALID      0x0080u
#define PCH2_HV_SMB_ADDR_PEC_EN     0x0200u
#define PCH2_HV_KMRN_MDIO_SLOW      0x0400u
#define PCH2_BM_WUC_HOST_WU_BIT     (1u << 4)
#define PCH2_HV_KMRN_FIFO_PREAMBLE_MASK  0x7000u
#define PCH2_HV_KMRN_FIFO_PREAMBLE_SHIFT 12
#define PCH2_HV_PM_CTRL_K1_ENABLE   0x4000u
#define PCH2_I82579_LPI_CTRL_ENABLE_MASK 0x6000u
#define PCH2_MII_CR_POWER_DOWN      0x0800u

/* EMI registers (docs/hw/pch2.md section 15.3) */
#define PCH2_EMI_EEE_ADVERTISEMENT  0x040E
#define PCH2_EMI_EEE_LP_ABILITY     0x040F
#define PCH2_EMI_MSE_THRESHOLD      0x084F
#define PCH2_EMI_EEE_PCS_STATUS     0x182E
#define PCH2_EMI_MSE_LINK_DOWN      0x2411
#define PCH2_EMI_RX_CONFIG          0x3412
#define PCH2_EMI_LPI_PLL_SHUT       0x4412
#define PCH2_EMI_LPI_UPDATE_TIMER   0x4805
#define PCH2_EMI_LPI_100_PLL_SHUT   (1u << 2)

/* ---- timeouts ------------------------------------------------------------- */

/* the software flag (docs/hw/pch2.md section 3.1): PHY_CFG_TIMEOUT 100 x
 * 1 ms for it to be free, SW_FLAG_TIMEOUT 1000 x 1 ms for it to stick */
#define PCH2_SWFLAG_FREE_MS     100
#define PCH2_SWFLAG_SET_MS      1000
/* the link-change budget (core/design.md "pch2", "Busy waits"): run from
 * MiniportHandleInterrupt and MiniportCheckForHang, so the waits are short
 * and an unfinished job is retried by e1k_link_update */
#define PCH2_SWFLAG_FAST_FREE_MS 2
#define PCH2_SWFLAG_FAST_SET_MS  10

/* ---- functions shared by pch2.c, pch2_phy.c, pch2_nvm.c ------------------- */

/* pch2.c: ownership (docs/hw/pch2.md section 3) */
int pch2_swflag_get(struct e1k_hw *hw, unsigned free_ms, unsigned set_ms);
void pch2_swflag_put(struct e1k_hw *hw);
static __inline__ int pch2_acquire(struct e1k_hw *hw)
{
    return pch2_swflag_get(hw, PCH2_SWFLAG_FREE_MS, PCH2_SWFLAG_SET_MS);
}
/* 1 while FWSM.RSPCIPHY stays 0 for 300 ms */
int pch2_reset_blocked(struct e1k_hw *hw);
void pch2_gate_phy_cfg(struct e1k_hw *hw, int gate);
int pch2_fw_valid(struct e1k_hw *hw);
int pch2_get_cfg_done(struct e1k_hw *hw);

/* pch2_phy.c: PHY access (docs/hw/pch2.md section 4); _locked with the
 * software flag held, the others take and release it */
int pch2_phy_rd_locked(struct e1k_hw *hw, u32 reg, u16 *val);
int pch2_phy_wr_locked(struct e1k_hw *hw, u32 reg, u16 val);
int pch2_phy_rd(struct e1k_hw *hw, u32 reg, u16 *val);
int pch2_phy_wr(struct e1k_hw *hw, u32 reg, u16 val);
int pch2_emi_rd_locked(struct e1k_hw *hw, u16 addr, u16 *val);
int pch2_emi_wr_locked(struct e1k_hw *hw, u16 addr, u16 val);
int pch2_kmrn_rd_locked(struct e1k_hw *hw, unsigned offset, u16 *val);
int pch2_kmrn_wr_locked(struct e1k_hw *hw, unsigned offset, u16 val);
int pch2_kmrn_rd(struct e1k_hw *hw, unsigned offset, u16 *val);
int pch2_kmrn_wr(struct e1k_hw *hw, unsigned offset, u16 val);
/* docs/hw/pch2.md sections 5 and 10 */
int pch2_init_phy_workarounds(struct e1k_hw *hw);
int pch2_get_phy_id(struct e1k_hw *hw);
int pch2_set_mdio_slow_mode(struct e1k_hw *hw);
int pch2_phy_hw_reset_generic(struct e1k_hw *hw);
int pch2_post_phy_reset(struct e1k_hw *hw);
int pch2_jumbo_workaround_off(struct e1k_hw *hw);
int pch2_eee_off_locked(struct e1k_hw *hw);
int pch2_k1_for_speed_locked(struct e1k_hw *hw, unsigned speed, u16 *pm_ctrl);
int pch2_link_up_work_locked(struct e1k_hw *hw);

/* pch2_nvm.c: the NVM in the platform flash, read only (section 6) */
int pch2_nvm_init(struct e1k_hw *hw);
int pch2_nvm_bank(struct e1k_hw *hw, u32 *bank);
int pch2_nvm_read(struct e1k_hw *hw, unsigned word, unsigned n, u16 *data);
void pch2_nvm_check(struct e1k_hw *hw);

#endif
