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
 * pch2.c - the 82579LM/V on the 6 and 7 Series PCH (family "pch2lan" of
 * Intel's shared code): identification, the software flag and FWSM, the
 * probe (PHY power-on, PHY ID, NVM), the MAC reset, init, link set-up,
 * the link-change work and the release (core/design.md "pch2"; the
 * sequences are docs/hw/pch2.md, cited by section).
 *
 * Ported from FreeBSD sys/dev/e1000/e1000_ich8lan.c, e1000_mac.c and
 * e1000_phy.c (Intel's BSD-3 shared code, pinned in docs/hw/README.md):
 * e1000_acquire_swflag_ich8lan, e1000_check_reset_block_ich8lan,
 * e1000_gate_hw_phy_config_ich8lan, e1000_get_cfg_done_ich8lan,
 * e1000_reset_hw_ich8lan, e1000_init_hw_ich8lan,
 * e1000_initialize_hw_bits_ich8lan, e1000_rar_set_pch2lan,
 * e1000_setup_link_ich8lan, e1000_setup_copper_link_ich8lan,
 * e1000_copper_link_setup_82577, e1000_phy_setup_autoneg,
 * e1000_phy_force_speed_duplex_82577, e1000_check_for_copper_link_ich8lan,
 * e1000_power_up_phy_copper.
 * Every deviation is in core/design.md "pch2" with its reason.
 */
#include "pch2.h"
#include "hw.h"
#include "../os.h"

/* e1000_disable_pcie_master_generic: 800 x 100 us */
#define MASTER_DISABLE_STEP_US  100
#define MASTER_DISABLE_US       (800 * MASTER_DISABLE_STEP_US)
/* e1000_lan_init_done_ich8lan: 1500 x 100 us */
#define LAN_INIT_DONE_TRIES     1500
#define LAN_INIT_DONE_STEP_US   100

/* ---- ownership: the software flag, FWSM (docs/hw/pch2.md section 3) ------ */

int pch2_swflag_get(struct e1k_hw *hw, unsigned free_ms, unsigned set_ms)
{
    u32 ext = 0;
    unsigned i;

    if (hw->pch2.flag_held) {
        os_log('E', "pch2: software flag taken twice (a bug in core/hw/pch2*.c)");
        return E1K_ERR_PARAM;
    }
    /* 1. wait until nobody holds it */
    for (i = 0;; i++) {
        ext = os_rd32(hw, E1K_EXTCNF_CTRL);
        if (!(ext & PCH2_EXTCNF_CTRL_SWFLAG))
            break;
        if (i >= free_ms) {
            hw->pch2.flag_timeouts++;
            os_log('E', "timeout after %u ms waiting for the software flag to be free "
                   "(already locked): EXTCNF_CTRL %08x FWSM %08x", i, ext,
                   os_rd32(hw, E1K_FWSM));
            return E1K_ERR_TIMEOUT;
        }
        os_msleep(1);
    }
    /* 2. claim it; 3. it must stick, else firmware or hardware has it */
    ext |= PCH2_EXTCNF_CTRL_SWFLAG;
    e1k_wr32(hw, E1K_EXTCNF_CTRL, ext);
    for (i = 0;; i++) {
        ext = os_rd32(hw, E1K_EXTCNF_CTRL);
        if (ext & PCH2_EXTCNF_CTRL_SWFLAG)
            break;
        if (i >= set_ms) {
            hw->pch2.flag_timeouts++;
            os_log('E', "timeout after %u ms waiting for the software flag to stick "
                   "(firmware or hardware has it): EXTCNF_CTRL %08x FWSM %08x", i, ext,
                   os_rd32(hw, E1K_FWSM));
            e1k_wr32(hw, E1K_EXTCNF_CTRL, ext & ~PCH2_EXTCNF_CTRL_SWFLAG);
            return E1K_ERR_TIMEOUT;
        }
        os_msleep(1);
    }
    hw->pch2.flag_held = 1;
    return E1K_OK;
}

void pch2_swflag_put(struct e1k_hw *hw)
{
    u32 ext = os_rd32(hw, E1K_EXTCNF_CTRL);

    hw->pch2.flag_held = 0;
    if (ext & PCH2_EXTCNF_CTRL_SWFLAG) {
        e1k_wr32(hw, E1K_EXTCNF_CTRL, ext & ~PCH2_EXTCNF_CTRL_SWFLAG);
    } else {
        hw->pch2.flag_lost++;
        os_log('W', "software flag released unexpectedly: EXTCNF_CTRL %08x FWSM %08x", ext,
               os_rd32(hw, E1K_FWSM));
    }
}

/* e1000_check_reset_block_ich8lan: FWSM.RSPCIPHY 0 means the ME blocks a
 * PHY reset; read again every 10 ms, 30 times (300 ms) */
int pch2_reset_blocked(struct e1k_hw *hw)
{
    u32 fwsm = 0;
    unsigned i;

    for (i = 0; i <= 30; i++) {
        fwsm = os_rd32(hw, E1K_FWSM);
        if (fwsm & PCH2_FWSM_RSPCIPHY)
            return 0;
        os_msleep(10);
    }
    os_log('W', "PHY reset blocked by the ME after %u ms: FWSM %08x (RSPCIPHY 0)", 10 * i,
           fwsm);
    return 1;
}

int pch2_fw_valid(struct e1k_hw *hw)
{
    return (os_rd32(hw, E1K_FWSM) & PCH2_FWSM_FW_VALID) != 0;
}

/* e1000_gate_hw_phy_config_ich8lan (docs/hw/pch2.md section 5.3) */
void pch2_gate_phy_cfg(struct e1k_hw *hw, int gate)
{
    u32 ext = os_rd32(hw, E1K_EXTCNF_CTRL);

    if (gate)
        ext |= PCH2_EXTCNF_CTRL_GATE_PHY_CFG;
    else
        ext &= ~PCH2_EXTCNF_CTRL_GATE_PHY_CFG;
    e1k_wr32(hw, E1K_EXTCNF_CTRL, ext);
}

/* e1000_get_cfg_done_ich8lan (docs/hw/pch2.md section 5.5): 10 ms, the
 * basic configuration (STATUS.LAN_INIT_DONE, a timeout is only logged),
 * PHYRA cleared, and a valid NVM bank required */
int pch2_get_cfg_done(struct e1k_hw *hw)
{
    u32 status = 0, bank = 0;
    unsigned i;

    os_msleep(10);
    for (i = 0; i < LAN_INIT_DONE_TRIES; i++) {
        status = os_rd32(hw, E1K_STATUS);
        os_udelay(LAN_INIT_DONE_STEP_US);
        if (status & PCH2_STATUS_LAN_INIT_DONE)
            break;
    }
    if (i == LAN_INIT_DONE_TRIES)
        os_log('W', "timeout after %u us waiting for STATUS.LAN_INIT_DONE: STATUS %08x",
               LAN_INIT_DONE_TRIES * LAN_INIT_DONE_STEP_US, status);
    status = os_rd32(hw, E1K_STATUS);
    e1k_wr32(hw, E1K_STATUS, status & ~PCH2_STATUS_LAN_INIT_DONE);
    status = os_rd32(hw, E1K_STATUS);
    if (status & PCH2_STATUS_PHYRA)
        e1k_wr32(hw, E1K_STATUS, status & ~PCH2_STATUS_PHYRA);
    else
        os_log('D', "STATUS.PHYRA not set after the PHY reset: STATUS %08x", status);
    if (pch2_nvm_bank(hw, &bank) != E1K_OK) {
        os_log('E', "PHY configuration: no valid NVM bank");
        return E1K_ERR_NVM;
    }
    return E1K_OK;
}

/* ---- probe: once, in the first reset (docs/hw/pch2.md section 2) --------- */

static int pch2_probe(struct e1k_hw *hw)
{
    u32 fwsm;
    int r;

    if (!hw->bar1) {
        os_log('E', "pch2: BAR1 (the flash registers) is not mapped; the NVM cannot be read");
        return E1K_ERR_NVM;
    }
    r = pch2_nvm_init(hw);
    if (r != E1K_OK)
        return r;

    /* the ownership state as the driver finds it (docs/hw/pch2.md section 3.4) */
    fwsm = os_rd32(hw, E1K_FWSM);
    hw->pch2.fwsm_at_probe = fwsm;
    os_log('I', "pch2 at start: FWSM %08x EXTCNF_CTRL %08x CTRL %08x CTRL_EXT %08x STATUS %08x "
           "FEXTNVM %08x PHY_CTRL %08x", fwsm, os_rd32(hw, E1K_EXTCNF_CTRL),
           os_rd32(hw, E1K_CTRL), os_rd32(hw, E1K_CTRL_EXT), os_rd32(hw, E1K_STATUS),
           os_rd32(hw, E1K_FEXTNVM), os_rd32(hw, E1K_PHY_CTRL));
    if (fwsm & PCH2_FWSM_FW_VALID) {
        hw->wr_arbiter_wa = 1;
        os_log('I', "pch2: the ME runs (FWSM.FW_VALID): register writes wait for "
               "FWSM.PCIM2PCI, tails are read back (core/design.md section 10)");
    }

    /* the PHY power-on flow, then the PHY ID (sections 5.1, 5.6) */
    r = pch2_init_phy_workarounds(hw);
    if (r != E1K_OK) {
        os_log('E', "pch2: PHY power-on flow failed (%d)", r);
        return r;
    }
    if (!hw->pch2.phy_id) {
        r = pch2_set_mdio_slow_mode(hw);
        if (r == E1K_OK)
            r = pch2_get_phy_id(hw);
        if (r != E1K_OK)
            return r;
    }
    if (hw->pch2.phy_id != PCH2_PHY_ID_82579) {
        os_log('E', "pch2: PHY id %08x is not an 82579 (%08x)", hw->pch2.phy_id,
               PCH2_PHY_ID_82579);
        return E1K_ERR_PHY;
    }
    os_log('I', "PHY id %08x (82579)", hw->pch2.phy_id);

    /* the NVM checksum, read only (section 6.6) */
    pch2_nvm_check(hw);
    hw->pch2.probed = 1;
    return E1K_OK;
}

/* The probe with its recovery (core/design.md section 10, "Re-enable"):
 * with the ME off nothing but the driver takes the software flag, so a
 * flag that does not stick or is lost while held means the controller is
 * not in the state a reset leaves; the driver's own resets do not bring it
 * back (seen on a Q77 board after a disable and enable, docs/hw/pch2.md section
 * 12). Then once: a PCI function reset (D3hot -> D0, core/pci.c), which
 * reloads the MAC from the NVM as a power-on does, and the probe again.
 * The probe runs only in the first reset, from MiniportInitialize. */
static int flag_broken(struct e1k_hw *hw, unsigned lost, unsigned timeouts)
{
    return !pch2_fw_valid(hw) &&
           (hw->pch2.flag_lost != lost || hw->pch2.flag_timeouts != timeouts);
}

static int probe_recover(struct e1k_hw *hw)
{
    unsigned lost = hw->pch2.flag_lost, timeouts = hw->pch2.flag_timeouts;
    int r = pch2_probe(hw);

    if (!flag_broken(hw, lost, timeouts))
        return r;
    os_log('E', "pch2: the software flag does not hold with the ME off (%u lost, %u "
           "timeouts in the probe): the controller is not as a reset leaves it; a PCI "
           "function reset and the probe again", hw->pch2.flag_lost - lost,
           hw->pch2.flag_timeouts - timeouts);
    hw->pch2.flag_held = 0;
    if (e1k_pci_pm_reset(hw) != E1K_OK)
        return r;
    hw->pch2.pm_resets++;
    hw->pch2.probed = 0;
    lost = hw->pch2.flag_lost;
    timeouts = hw->pch2.flag_timeouts;
    r = pch2_probe(hw);
    if (flag_broken(hw, lost, timeouts))
        os_log('E', "pch2: the software flag still does not hold after the function reset "
               "(%u lost, %u timeouts); the PHY work that needs it is skipped (a cold boot "
               "clears this)", hw->pch2.flag_lost - lost, hw->pch2.flag_timeouts - timeouts);
    else
        os_log('I', "pch2: the function reset brought the controller back (the software "
               "flag holds)");
    return r;
}

/* ---- the MAC reset (docs/hw/pch2.md section 7) ------------------------------ */

static int reset_pch2(struct e1k_hw *hw)
{
    u32 ctrl, v;
    int r, phy_reset = 0;

    if (!hw->pch2.probed) {
        r = probe_recover(hw);
        if (r != E1K_OK)
            return r;
    }
    hw->pch2.mac_forced = 0; /* the reset and the set-up rewrite CTRL */
    /* the packet buffer split before the reset (section 8.1 step 1) */
    e1k_wr32(hw, E1K_PBA, PCH2_PBA_26K);

    /* 1. master disable; a timeout is logged and the reset goes on */
    e1k_wr32(hw, E1K_CTRL, os_rd32(hw, E1K_CTRL) | E1K_CTRL_GIO_MASTER_DISABLE);
    (void)e1k_poll(hw, E1K_STATUS, E1K_STATUS_GIO_MASTER_ENABLE, 0, MASTER_DISABLE_STEP_US,
                   MASTER_DISABLE_US, "STATUS.GIO_MASTER_ENABLE clear");
    /* 2., 3. interrupts masked, receive and transmit off, 10 ms */
    e1k_wr32(hw, E1K_IMC, 0xFFFFFFFFu);
    e1k_wr32(hw, E1K_RCTL, 0);
    e1k_wr32(hw, E1K_TCTL, E1K_TCTL_PSP);
    (void)os_rd32(hw, E1K_STATUS);
    os_msleep(10);

    /* 4. the PHY with the MAC unless the ME blocks it; gated on a
     * non-managed 82579 */
    ctrl = os_rd32(hw, E1K_CTRL);
    if (!pch2_reset_blocked(hw)) {
        ctrl |= E1K_CTRL_PHY_RST;
        phy_reset = 1;
        if (!pch2_fw_valid(hw))
            pch2_gate_phy_cfg(hw, 1);
    }
    /* 5. the software flag across the reset; a failure is logged and not
     * acted on, as in the shared code */
    (void)pch2_acquire(hw);
    /* 7. the reset; no flush (it hangs the hardware), 20 ms */
    e1k_wr32(hw, E1K_CTRL, ctrl | E1K_CTRL_RST);
    hw->pch2.flag_held = 0; /* 10. the reset cleared SWFLAG */
    os_msleep(20);
    /* 9. the PHY configuration counter: 50 ms */
    v = os_rd32(hw, PCH2_FEXTNVM3);
    v = (v & ~PCH2_FEXTNVM3_PHY_CFG_COUNTER_MASK) | PCH2_FEXTNVM3_PHY_CFG_COUNTER_50MSEC;
    e1k_wr32(hw, PCH2_FEXTNVM3, v);
    /* 11. after a PHY reset */
    if (phy_reset) {
        r = pch2_get_cfg_done(hw);
        if (r == E1K_OK)
            r = pch2_post_phy_reset(hw);
        if (r != E1K_OK)
            return r;
    }
    /* 12. pending causes cleared; 13. the band-gap bias */
    e1k_wr32(hw, E1K_IMC, 0xFFFFFFFFu);
    (void)os_rd32(hw, E1K_ICR);
    e1k_wr32(hw, PCH2_KABGTXD, os_rd32(hw, PCH2_KABGTXD) | PCH2_KABGTXD_BGSQLBIAS);

    /* the reset undid the link-up work: a PHY reset puts K1 back on
     * (section 10 item 4), and e1k_tx_init writes TIPG with IPGT 8 even
     * without one (10 Mbit/s half duplex wants 0xFF). If the link was up,
     * the work is done again at the next e1k_link_update even if that one
     * misses the link going down and up. */
    hw->link_work_pending = hw->link.up;
    return E1K_OK;
}

/* ---- the MAC address (docs/hw/pch2.md section 6.5) -------------------------- */

static int addr_valid(const u8 *a)
{
    return !(a[0] & 1) && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]) != 0;
}

static int read_mac_addr_pch2(struct e1k_hw *hw)
{
    u32 ral = os_rd32(hw, E1K_RAL0), rah = os_rd32(hw, E1K_RAH0);
    u8 *a = hw->perm_addr;
    u16 w[3] = { 0, 0, 0 };
    unsigned i;

    /* the hardware loads NVM words 0-2 into RAR0 at reset */
    a[0] = (u8)ral; a[1] = (u8)(ral >> 8); a[2] = (u8)(ral >> 16); a[3] = (u8)(ral >> 24);
    a[4] = (u8)rah; a[5] = (u8)(rah >> 8);
    if ((rah & E1K_RAH_AV) && addr_valid(a))
        return E1K_OK;
    os_log('W', "RAR0 %08x %08x holds no valid address; reading NVM words 0-2 from the flash",
           ral, rah);
    if (pch2_nvm_read(hw, 0, 3, w) != E1K_OK)
        return E1K_ERR_NVM;
    for (i = 0; i < 3; i++) {
        a[2 * i] = (u8)w[i];
        a[2 * i + 1] = (u8)(w[i] >> 8);
    }
    if (!addr_valid(a)) {
        os_log('E', "the NVM's address %02x:%02x:%02x:%02x:%02x:%02x is not valid", a[0],
               a[1], a[2], a[3], a[4], a[5]);
        return E1K_ERR_NVM;
    }
    os_log('I', "address %02x:%02x:%02x:%02x:%02x:%02x from the NVM", a[0], a[1], a[2], a[3],
           a[4], a[5]);
    return E1K_OK;
}

/* ---- link set-up (docs/hw/pch2.md sections 8.3, 8.4) ------------------------- */

/* e1000_copper_link_setup_82577: CRS on transmit (half duplex), downshift,
 * MDI/MDI-X, master/slave left to the hardware default. MDI/MDI-X is
 * automatic when autonegotiating (hw->phy.mdix 0 of the references) and
 * MDI (hw->phy.mdix 1) with a speed forced by ForceLink, unless hw->mdix
 * (DebugMdix) sets MDI or MDI-X (hw->phy.mdix 1 or 2) in both. Deviation (core/design.md
 * "pch2"): the references keep automatic MDI/MDI-X when forced on this
 * PHY; their IGP and M88 forced paths force MDI ("requires MDI forced
 * whenever speed and duplex are forced"), and a forced 100 Mb/s with it
 * automatic got no link at all on a Q77 board. */
static u16 mdix_bits(const struct e1k_hw *hw)
{
    switch (hw->mdix) {
    case E1K_MDIX_MDI: return 0;
    case E1K_MDIX_MDIX: return PCH2_I82577_PHY_CTRL2_MANUAL_MDIX;
    default:
        return E1K_LINK_FORCED(hw) ? 0 : PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX;
    }
}

static int copper_setup_82577(struct e1k_hw *hw)
{
    u16 mdix = mdix_bits(hw);
    u16 v = 0;
    int r = pch2_phy_rd(hw, PCH2_I82577_CFG_REG, &v);

    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_I82577_CFG_REG,
                        (u16)(v | PCH2_I82577_CFG_ASSERT_CRS_ON_TX |
                              PCH2_I82577_CFG_ENABLE_DOWNSHIFT));
    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_I82577_PHY_CTRL_2, &v);
    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_I82577_PHY_CTRL_2,
                        (u16)((v & ~PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK) | mdix));
    /* e1000_set_master_slave_mode with the hardware default: 0.9 as it is */
    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_1000T_CTRL), &v);
    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_1000T_CTRL), v);
    return r;
}

/* EEE off before autonegotiation (core/design.md "pch2"): advertisement 0,
 * the LPI enables cleared (docs/hw/pch2.md section 10 item 6) */
static int eee_off(struct e1k_hw *hw)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_emi_wr_locked(hw, PCH2_EMI_EEE_ADVERTISEMENT, 0);
    if (r == E1K_OK)
        r = pch2_eee_off_locked(hw);
    pch2_swflag_put(hw);
    return r;
}

/* autonegotiation (e1000_phy_setup_autoneg, e1000_copper_link_autoneg):
 * the modes of SpeedDuplex (10/100 half and full and 1000 full for 0, the
 * one mode for 1-5, core/design.md "Link modes"); no pause (flow control off);
 * then restart */
static int autoneg(struct e1k_hw *hw)
{
    u16 anar = 0, gbcr = 0, bmcr = 0, an_bits = 0, gb_bits = 0;
    unsigned adv = e1k_autoneg_advertised(hw, &an_bits, &gb_bits);
    int r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_AUTONEG_ADV), &anar);

    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_1000T_CTRL), &gbcr);
    if (r != E1K_OK)
        return r;
    anar &= (u16)~(E1K_NWAY_AR_100TX_FD | E1K_NWAY_AR_100TX_HD | E1K_NWAY_AR_10T_FD |
                   E1K_NWAY_AR_10T_HD | E1K_NWAY_AR_PAUSE | E1K_NWAY_AR_ASM_DIR);
    gbcr &= (u16)~(E1K_CR_1000T_HD_CAPS | E1K_CR_1000T_FD_CAPS);
    anar |= an_bits;
    gbcr |= gb_bits;
    r = pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_AUTONEG_ADV), anar);
    if (r == E1K_OK)
        r = pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_1000T_CTRL), gbcr);
    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &bmcr);
    if (r != E1K_OK)
        return r;
    bmcr |= E1K_MII_CR_AN_ENABLE | E1K_MII_CR_RESTART_AN;
    r = pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), bmcr);
    os_log(hw->speed_duplex == E1K_SD_AUTO ? 'D' : 'I',
           "autonegotiation (speed/duplex %u, modes %02x): advertising %04x / %04x, PHY "
           "control %04x", hw->speed_duplex, adv, anar, gbcr, bmcr);
    return r;
}

/* K1 by the speed about to be forced, before the PHY is forced
 * (core/design.md "pch2"): off at 100, the beacon 16 us at 10; the
 * link-up work does it again */
static int k1_for_forced(struct e1k_hw *hw, unsigned speed, u16 *pm)
{
    int r = pch2_acquire(hw);

    if (r != E1K_OK)
        return r;
    r = pch2_k1_for_speed_locked(hw, speed, pm);
    pch2_swflag_put(hw);
    return r;
}

/* e1000_phy_force_speed_duplex_82577 with e1000_phy_force_speed_duplex_setup
 * (ForceLink with SpeedDuplex 1-4): MAC and PHY forced to 10 or 100, half
 * or full; no PHY reset (the 82577 family takes 0.0 as written, both
 * references); K1 by the forced speed first; 0.0 and 0.18 read back for
 * the log */
static int force_speed_duplex(struct e1k_hw *hw)
{
    int fast = hw->speed_duplex == E1K_SD_100_HALF || hw->speed_duplex == E1K_SD_100_FULL;
    u16 bmcr = 0, back = 0, ctrl2 = 0, pm = 0;
    u32 ctrl;
    int r = k1_for_forced(hw, fast ? 100 : 10, &pm);

    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &bmcr);
    if (r != E1K_OK)
        return r;
    ctrl = os_rd32(hw, E1K_CTRL);
    ctrl |= E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX;
    ctrl &= ~(E1K_CTRL_SPD_SEL | E1K_CTRL_ASDE | E1K_CTRL_FD);
    bmcr &= (u16)~(E1K_MII_CR_AN_ENABLE | E1K_MII_CR_FULL_DUPLEX | E1K_MII_CR_SPEED_100 |
                   E1K_MII_CR_SPEED_1000);
    if (hw->speed_duplex == E1K_SD_10_FULL || hw->speed_duplex == E1K_SD_100_FULL) {
        ctrl |= E1K_CTRL_FD;
        bmcr |= E1K_MII_CR_FULL_DUPLEX;
    }
    if (fast) {
        ctrl |= E1K_CTRL_SPD_100;
        bmcr |= E1K_MII_CR_SPEED_100;
    }
    e1k_wr32(hw, E1K_CTRL, ctrl);
    r = pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), bmcr);
    os_udelay(1);
    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &back);
    if (r == E1K_OK)
        r = pch2_phy_rd(hw, PCH2_I82577_PHY_CTRL_2, &ctrl2);
    os_log('I', "link forced (speed/duplex %u): CTRL %08x, PHY control %04x, read back %04x; "
           "0.18 %04x (MDI/MDI-X %s), 770.17 %04x (K1 %s)", hw->speed_duplex, ctrl, bmcr,
           back, ctrl2,
           (ctrl2 & PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX) ? "automatic" :
           (ctrl2 & PCH2_I82577_PHY_CTRL2_MANUAL_MDIX) ? "MDI-X" : "MDI",
           pm, (pm & PCH2_HV_PM_CTRL_K1_ENABLE) ? "on" : "off");
    return r;
}

/* e1000_power_up_phy_copper (Linux's e1000e_power_up_phy at open and
 * resume): 0.0's power-down bit cleared; written only when it is set
 * (core/design.md "pch2") */
static int power_up_phy(struct e1k_hw *hw)
{
    u16 bmcr = 0;
    int r = pch2_phy_rd(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &bmcr);

    if (r != E1K_OK || !(bmcr & PCH2_MII_CR_POWER_DOWN))
        return r;
    os_log('W', "the PHY was powered down (0.0 %04x); powering it up", bmcr);
    return pch2_phy_wr(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG),
                       (u16)(bmcr & ~PCH2_MII_CR_POWER_DOWN));
}

/* e1000_setup_copper_link_ich8lan */
static int setup_copper(struct e1k_hw *hw)
{
    u32 ctrl = os_rd32(hw, E1K_CTRL);
    u16 v = 0;
    int r;

    /* 0. the PHY powered */
    r = power_up_phy(hw);
    if (r != E1K_OK)
        return r;
    /* 1. link up, speed and duplex from the PHY; no pause (flow control
     * off) */
    ctrl |= E1K_CTRL_SLU;
    ctrl &= ~(E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_RFCE | E1K_CTRL_TFCE);
    e1k_wr32(hw, E1K_CTRL, ctrl);
    /* 2. the Kumeran timeouts ("erroneous timeouts at 10 Mb/s") */
    r = pch2_kmrn_wr(hw, PCH2_KMRN_TIMEOUTS, 0xFFFF);
    if (r == E1K_OK)
        r = pch2_kmrn_rd(hw, PCH2_KMRN_INBAND_PARAM, &v);
    if (r == E1K_OK)
        r = pch2_kmrn_wr(hw, PCH2_KMRN_INBAND_PARAM, (u16)(v | 0x3F));
    /* 3. the 82577-family PHY set-up */
    if (r == E1K_OK)
        r = copper_setup_82577(hw);
    /* EEE off before the link is negotiated */
    if (r == E1K_OK)
        r = eee_off(hw);
    if (r != E1K_OK)
        return r;
    /* 4. autonegotiation, or the speed forced (ForceLink); no wait for
     * the result */
    return E1K_LINK_FORCED(hw) ? force_speed_duplex(hw) : autoneg(hw);
}

/* e1000_setup_link_ich8lan with flow control off: the PHY part unless the
 * ME blocks it, then the pause timer registers as Intel writes them and
 * the watermarks 0 */
static int setup_link_pch2(struct e1k_hw *hw)
{
    int r;

    if (!pch2_reset_blocked(hw)) {
        r = setup_copper(hw);
        if (r != E1K_OK)
            return r;
    } else {
        os_log('W', "pch2: the ME blocks the PHY; link set-up left to it");
    }
    e1k_wr32(hw, E1K_FCTTV, PCH2_FC_PAUSE_TIME);
    e1k_wr32(hw, PCH2_FCRTV_PCH, PCH2_FC_REFRESH_TIME);
    r = pch2_phy_wr(hw, PCH2_PORT_CTRL_27, PCH2_FC_PAUSE_TIME);
    e1k_wr32(hw, E1K_FCRTL, 0);
    e1k_wr32(hw, E1K_FCRTH, 0);
    return r;
}

/* ---- init (docs/hw/pch2.md sections 8.1, 8.2) -------------------------------- */

/* e1000_initialize_hw_bits_ich8lan (section 8.2 step 1) */
static void hw_bits_pch2(struct e1k_hw *hw)
{
    u32 v;

    e1k_wr32(hw, E1K_CTRL_EXT,
            os_rd32(hw, E1K_CTRL_EXT) | PCH2_CTRL_EXT_BIT22 | PCH2_CTRL_EXT_PHYPDEN);
    e1k_wr32(hw, E1K_TXDCTL0, os_rd32(hw, E1K_TXDCTL0) | (1u << 22));
    e1k_wr32(hw, E1K_TXDCTL1, os_rd32(hw, E1K_TXDCTL1) | (1u << 22));
    e1k_wr32(hw, E1K_TARC0,
            os_rd32(hw, E1K_TARC0) | (1u << 23) | (1u << 24) | (1u << 26) | (1u << 27));
    v = os_rd32(hw, PCH2_TARC1);
    if (os_rd32(hw, E1K_TCTL) & PCH2_TCTL_MULR)
        v &= ~(1u << 28);
    else
        v |= 1u << 28;
    v |= (1u << 24) | (1u << 26) | (1u << 30);
    e1k_wr32(hw, PCH2_TARC1, v);
    e1k_wr32(hw, E1K_RFCTL, os_rd32(hw, E1K_RFCTL) | PCH2_RFCTL_NFSW_DIS | PCH2_RFCTL_NFSR_DIS);
}

/* e1000_rar_set_pch2lan with a zero address: SHRA[n] cleared under the
 * software flag, checked (the ME may have locked it) */
static void clear_shra(struct e1k_hw *hw, unsigned n)
{
    if (pch2_acquire(hw) != E1K_OK) {
        os_log('W', "SHRA[%u] not cleared: no software flag", n);
        return;
    }
    e1k_wr32(hw, PCH2_SHRAL(n), 0);
    (void)os_rd32(hw, E1K_STATUS);
    e1k_wr32(hw, PCH2_SHRAH(n), 0);
    (void)os_rd32(hw, E1K_STATUS);
    pch2_swflag_put(hw);
    if (os_rd32(hw, PCH2_SHRAL(n)) != 0 || os_rd32(hw, PCH2_SHRAH(n)) != 0)
        os_log('W', "SHRA[%u] might be locked by the ME: SHRAL %08x SHRAH %08x FWSM %08x", n,
               os_rd32(hw, PCH2_SHRAL(n)), os_rd32(hw, PCH2_SHRAH(n)), os_rd32(hw, E1K_FWSM));
}

static int init_hw_pch2(struct e1k_hw *hw)
{
    unsigned i;
    u32 v;
    int r;

    /* the driver has the hardware now; no wake-up (section 8.1 step 4) */
    e1k_wr32(hw, E1K_CTRL_EXT, os_rd32(hw, E1K_CTRL_EXT) | E1K_CTRL_EXT_DRV_LOAD);
    e1k_wr32(hw, PCH2_WUC, 0);
    e1k_wr32(hw, PCH2_WUFC, 0);

    /* section 8.2 */
    hw_bits_pch2(hw);
    e1k_set_rar0(hw, hw->addr);
    for (i = 0; i < PCH2_SHRA_ENTRIES; i++)
        clear_shra(hw, i);
    e1k_clear_mta(hw);
    r = setup_link_pch2(hw);
    if (r != E1K_OK)
        return r;

    /* the jumbo workaround with "off" before the driver's RCTL write: it
     * clears RCTL.SECRC, e1k_set_filter sets it again (section 9) */
    r = pch2_jumbo_workaround_off(hw);
    if (r != E1K_OK)
        return r;

    /* transmit descriptor write-back one at a time, prefetch 31 */
    for (i = 0; i < 2; i++) {
        unsigned reg = i ? E1K_TXDCTL1 : E1K_TXDCTL0;
        v = os_rd32(hw, reg);
        v = (v & ~E1K_TXDCTL_WTHRESH_MASK) | E1K_TXDCTL_FULL_TX_DESC_WB;
        v = (v & ~PCH2_TXDCTL_PTHRESH_MASK) | PCH2_TXDCTL_MAX_TX_DESC_PREFETCH;
        e1k_wr32(hw, reg, v);
    }
    /* snoop everything (e1000_set_pcie_no_snoop_generic with
     * ~PCIE_NO_SNOOP_ALL, as both references write it) */
    v = os_rd32(hw, E1K_GCR);
    v = (v & ~PCH2_PCIE_NO_SNOOP_ALL) | ~PCH2_PCIE_NO_SNOOP_ALL;
    e1k_wr32(hw, E1K_GCR, v);
    /* relaxed ordering off */
    e1k_wr32(hw, E1K_CTRL_EXT, os_rd32(hw, E1K_CTRL_EXT) | PCH2_CTRL_EXT_RO_DIS);
    e1k_stats_clear_hw(hw);
    e1k_wr32(hw, E1K_VET, PCH2_VET_8100);
    return E1K_OK;
}

/* ---- link change (docs/hw/pch2.md section 11) --------------------------------- */

/* Runs from MiniportHandleInterrupt and MiniportCheckForHang: the flag
 * wait is short (core/design.md "pch2", "Busy waits"); if it runs out the
 * work is left pending and e1k_link_update runs it again at the next link
 * check. A PHY error is logged and not retried. */
static void link_change_pch2(struct e1k_hw *hw)
{
    int r;

    hw->link_work_pending = 0;
    if (!hw->link.up) {
        /* the MAC forced to a speed by parallel detection: back to the
         * PHY's speed for the next link (pch2_phy.c mac_to_phy_speed) */
        if (hw->pch2.mac_forced) {
            e1k_wr32(hw, E1K_CTRL,
                     os_rd32(hw, E1K_CTRL) & ~(E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX));
            hw->pch2.mac_forced = 0;
            os_log('I', "link down: the MAC's speed no longer forced (CTRL %08x)",
                   os_rd32(hw, E1K_CTRL));
        }
        return;
    }
    r = pch2_swflag_get(hw, PCH2_SWFLAG_FAST_FREE_MS, PCH2_SWFLAG_FAST_SET_MS);
    if (r != E1K_OK) {
        hw->link_work_pending = 1;
        os_log('W', "link-up work (K1, TIPG, EEE) deferred: the software flag is busy; "
               "again at the next link check");
        return;
    }
    r = pch2_link_up_work_locked(hw);
    pch2_swflag_put(hw);
    if (r != E1K_OK)
        os_log('E', "link-up work (K1, TIPG, EEE) failed (%d)", r);
}

/* e1k_hw_link_diag: one software flag with the short wait (it may run from
 * MiniportCheckForHang), the PHY's control 0.0, status 0.1 (read twice,
 * the link bit latches low), partner ability 0.5, the MDI/MDI-X set-up
 * 0.18, 0.26 (link, speed, autonegotiation complete, MDI-X) and 770.17
 * (K1) */
void pch2_link_diag(struct e1k_hw *hw, const char *why)
{
    u32 ctrl = os_rd32(hw, E1K_CTRL), status = os_rd32(hw, E1K_STATUS);
    u16 bmcr = 0, bmsr = 0, anar = 0, gbcr = 0, lpa = 0, ctrl2 = 0, st = 0, pm = 0;
    int r;

    if (pch2_swflag_get(hw, PCH2_SWFLAG_FAST_FREE_MS, PCH2_SWFLAG_FAST_SET_MS) != E1K_OK) {
        os_log('I', "link diag (%s): CTRL %08x STATUS %08x; PHY not read (software flag "
               "busy)", why, ctrl, status);
        return;
    }
    r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_CTRL_REG), &bmcr);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_STATUS_REG), &bmsr);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_STATUS_REG), &bmsr);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_AUTONEG_ADV), &anar);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, E1K_PHY_1000T_CTRL), &gbcr);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_PHY_REG(0, 5), &lpa);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_I82577_PHY_CTRL_2, &ctrl2);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_HV_M_STATUS, &st);
    if (r == E1K_OK)
        r = pch2_phy_rd_locked(hw, PCH2_HV_PM_CTRL, &pm);
    pch2_swflag_put(hw);
    os_log('I', "link diag (%s): CTRL %08x STATUS %08x, speed/duplex %u%s; PHY 0.0 %04x "
           "0.1 %04x 0.4 %04x 0.9 %04x 0.5 %04x 0.18 %04x 0.26 %04x 770.17 %04x%s", why, ctrl,
           status, hw->speed_duplex, E1K_LINK_FORCED(hw) ? " forced" : "", bmcr, bmsr, anar,
           gbcr, lpa, ctrl2, st, pm,
           r == E1K_OK ? "" : " (a PHY read failed)");
}

/* ---- release (docs/hw/pch2.md section 12) ------------------------------------ */

/* after the reset of e1k_hw_stop: control back to firmware, no wake-up;
 * the PHY stays powered and PHY_CTRL and the OEM bits are left alone */
static void release_pch2(struct e1k_hw *hw)
{
    e1k_wr32(hw, E1K_CTRL_EXT, os_rd32(hw, E1K_CTRL_EXT) & ~E1K_CTRL_EXT_DRV_LOAD);
    e1k_wr32(hw, PCH2_WUC, 0);
    e1k_wr32(hw, PCH2_WUFC, 0);
}

/* ---- attach: no hardware access (BAR0 is not mapped yet) --------------------- */

int e1k_pch2_attach(struct e1k_hw *hw)
{
    hw->mta_regs = PCH2_MTA_REGS;
    hw->pch2.probed = 0;
    hw->pch2.phy_id = 0;
    hw->pch2.fwsm_at_probe = 0;
    hw->pch2.flash_base = 0;
    hw->pch2.bank_words = 0;
    hw->pch2.flag_held = 0;
    hw->pch2.flag_timeouts = 0;
    hw->pch2.flag_lost = 0;
    hw->pch2.pm_resets = 0;
    hw->pch2.mac_forced = 0;
    os_log('I', "8086:%04x is an 82579%s (pch2)", hw->device_id,
           hw->device_id == E1K_DEV_82579LM ? "LM" : "V");
    return E1K_OK;
}

const struct e1k_hw_ops e1k_ops_pch2 = {
    "pch2",
    reset_pch2,
    read_mac_addr_pch2,
    init_hw_pch2,
    setup_link_pch2,
    link_change_pch2,
    release_pch2,
};
