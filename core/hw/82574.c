/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * 82574.c - the Intel 82574L, the controller QEMU's e1000e device models
 * (core/design.md "The 82574L"; register facts in docs/hw/82574.md).
 *
 * The sequences follow Intel's shared code (FreeBSD sys/dev/e1000,
 * e1000_82571.c and e1000_mac.c: e1000_reset_hw_82571, e1000_init_hw_82571,
 * e1000_setup_link_generic, e1000_setup_copper_link_82571,
 * e1000_read_mac_addr_generic, e1000_read_nvm_eerd) step by step, in this
 * project's own code (direction 5); the steps left out are listed in
 * core/design.md with the reason. The family exists for the VM: a result on
 * it proves nothing about the 82579 (direction 10).
 */
#include "hw.h"
#include "../os.h"

#define PHY_ADDR E1K_PHY_ADDR_82574

/* e1000_disable_pcie_master_generic: MASTER_DISABLE_TIMEOUT 800 x 100 us */
#define MASTER_DISABLE_STEP_US  100
#define MASTER_DISABLE_US       (800 * MASTER_DISABLE_STEP_US)
/* e1000_get_auto_rd_done_generic: AUTO_READ_DONE_TIMEOUT 10 x 1 ms */
#define AUTO_RD_US              10000
/* e1000_get_hw_semaphore_82573: MDIO_OWNERSHIP_TIMEOUT 10 x 2 ms */
#define MDIO_OWNERSHIP_TRIES    10
/* e1000_poll_eerd_eewr_done: 100000 x 5 us */
#define EERD_STEP_US            5
#define EERD_US                 (100000 * EERD_STEP_US)
/* the 82574's default flow control pause time (FreeBSD if_em.h,
 * EM_FC_PAUSE_TIME) */
#define FC_PAUSE_TIME_82574     0x0680u

/* MDIO software ownership (EXTCNF_CTRL bit 5), taken around the MAC reset:
 * after a reset the ownership defaults to firmware */
static int get_mdio_ownership(struct e1k_hw *hw)
{
    u32 ext = os_rd32(hw, E1K_EXTCNF_CTRL);
    unsigned i;

    for (i = 0; i < MDIO_OWNERSHIP_TRIES; i++) {
        ext |= E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP;
        e1k_wr32(hw, E1K_EXTCNF_CTRL, ext);
        ext = os_rd32(hw, E1K_EXTCNF_CTRL);
        if (ext & E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP)
            return E1K_OK;
        os_msleep(2);
    }
    os_log('E', "timeout after %u ms waiting for MDIO software ownership: EXTCNF_CTRL %08x",
           2 * MDIO_OWNERSHIP_TRIES, ext);
    e1k_wr32(hw, E1K_EXTCNF_CTRL, ext & ~E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP);
    return E1K_ERR_TIMEOUT;
}

static void put_mdio_ownership(struct e1k_hw *hw)
{
    e1k_wr32(hw, E1K_EXTCNF_CTRL,
            os_rd32(hw, E1K_EXTCNF_CTRL) & ~E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP);
}

static int reset_82574(struct e1k_hw *hw)
{
    int owned, r;

    /* 1. stop bus mastering and wait for requests in flight; a timeout is
     * logged and the reset goes ahead, as in the shared code */
    e1k_wr32(hw, E1K_CTRL, os_rd32(hw, E1K_CTRL) | E1K_CTRL_GIO_MASTER_DISABLE);
    (void)e1k_poll(hw, E1K_STATUS, E1K_STATUS_GIO_MASTER_ENABLE, 0, MASTER_DISABLE_STEP_US,
                   MASTER_DISABLE_US, "STATUS.GIO_MASTER_ENABLE clear");

    /* 2. interrupts masked, receive and transmit off, 10 ms for the
     * queues to drain */
    e1k_wr32(hw, E1K_IMC, 0xFFFFFFFFu);
    e1k_wr32(hw, E1K_RCTL, 0);
    e1k_wr32(hw, E1K_TCTL, E1K_TCTL_PSP);
    (void)os_rd32(hw, E1K_STATUS);
    os_msleep(10);

    /* 3. the global reset, holding MDIO ownership across it */
    owned = get_mdio_ownership(hw) == E1K_OK;
    e1k_wr32(hw, E1K_CTRL, os_rd32(hw, E1K_CTRL) | E1K_CTRL_RST);
    if (owned)
        put_mdio_ownership(hw);

    /* 4. the NVM auto-read after reset; the PHY configuration from the
     * NVM starts after it, 25 ms for that */
    r = e1k_poll(hw, E1K_EECD, E1K_EECD_AUTO_RD, E1K_EECD_AUTO_RD, 1000, AUTO_RD_US,
                 "EECD.AUTO_RD after reset");
    if (r != E1K_OK)
        return r;
    os_msleep(25);

    /* 5. pending interrupt causes cleared */
    e1k_wr32(hw, E1K_IMC, 0xFFFFFFFFu);
    (void)os_rd32(hw, E1K_ICR);
    return E1K_OK;
}

static int addr_valid(const u8 *a)
{
    return !(a[0] & 1) && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]) != 0;
}

static int read_nvm_word(struct e1k_hw *hw, unsigned word, u16 *val)
{
    int r;

    e1k_wr32(hw, E1K_EERD, ((u32)word << E1K_EERD_ADDR_SHIFT) | E1K_EERD_START);
    r = e1k_poll(hw, E1K_EERD, E1K_EERD_DONE, E1K_EERD_DONE, EERD_STEP_US, EERD_US,
                 "EERD.DONE");
    if (r != E1K_OK)
        return E1K_ERR_NVM;
    *val = (u16)(os_rd32(hw, E1K_EERD) >> E1K_EERD_DATA_SHIFT);
    return E1K_OK;
}

static int read_mac_addr_82574(struct e1k_hw *hw)
{
    u32 ral = os_rd32(hw, E1K_RAL0), rah = os_rd32(hw, E1K_RAH0);
    u8 *a = hw->perm_addr;
    unsigned i;
    u16 w;

    /* the hardware loads RAR0 from the NVM at reset */
    a[0] = (u8)ral; a[1] = (u8)(ral >> 8); a[2] = (u8)(ral >> 16); a[3] = (u8)(ral >> 24);
    a[4] = (u8)rah; a[5] = (u8)(rah >> 8);
    if ((rah & E1K_RAH_AV) && addr_valid(a))
        return E1K_OK;
    os_log('W', "RAR0 %08x %08x holds no valid address; reading the NVM", ral, rah);
    /* fallback: NVM words 0 to 2 through EERD */
    for (i = 0; i < 3; i++) {
        if (read_nvm_word(hw, i, &w) != E1K_OK)
            return E1K_ERR_NVM;
        a[2 * i] = (u8)w;
        a[2 * i + 1] = (u8)(w >> 8);
    }
    if (!addr_valid(a)) {
        os_log('E', "the NVM's address %02x:%02x:%02x:%02x:%02x:%02x is not valid", a[0],
               a[1], a[2], a[3], a[4], a[5]);
        return E1K_ERR_NVM;
    }
    return E1K_OK;
}

/* PHY registers above 15 are paged on the BM PHY: page 0 through register
 * 22 first (e1000_write_phy_reg_bm2) */
static int phy_write_page0(struct e1k_hw *hw, unsigned reg, u16 val)
{
    int r = E1K_OK;

    if (reg > 15)
        r = e1k_phy_write(hw, PHY_ADDR, E1K_BM_PHY_PAGE_SELECT, 0);
    if (r == E1K_OK)
        r = e1k_phy_write(hw, PHY_ADDR, reg, val);
    return r;
}

/* the PHY takes changes of its control registers with a software reset
 * (e1000_phy_sw_reset_generic) */
static int phy_commit(struct e1k_hw *hw)
{
    u16 bmcr;
    int r = e1k_phy_read(hw, PHY_ADDR, E1K_PHY_CTRL_REG, &bmcr);

    if (r == E1K_OK)
        r = e1k_phy_write(hw, PHY_ADDR, E1K_PHY_CTRL_REG, (u16)(bmcr | E1K_MII_CR_RESET));
    os_udelay(1);
    return r;
}

/* e1000_copper_link_setup_m88 for the BM PHY: MDI/MDI-X automatic,
 * polarity correction on, downshift off and committed, then on; on the R2
 * PHY registers 29 and 30; commit */
static int phy_setup_m88(struct e1k_hw *hw, u32 phy_id)
{
    u16 pscr = 0;
    int r = e1k_phy_write(hw, PHY_ADDR, E1K_BM_PHY_PAGE_SELECT, 0);

    if (r == E1K_OK)
        r = e1k_phy_read(hw, PHY_ADDR, E1K_M88_PHY_SPEC_CTRL, &pscr);
    if (r != E1K_OK)
        return r;
    pscr = (u16)((pscr & ~E1K_M88_PSCR_POLARITY_REVERSAL) | E1K_M88_PSCR_AUTO_X_MODE);
    if (phy_id == E1K_BME1000_E_PHY_ID_R2) {
        r = phy_write_page0(hw, E1K_M88_PHY_SPEC_CTRL,
                            (u16)(pscr & ~E1K_BME1000_PSCR_DOWNSHIFT));
        if (r == E1K_OK)
            r = phy_commit(hw);
        if (r != E1K_OK)
            return r;
    }
    r = phy_write_page0(hw, E1K_M88_PHY_SPEC_CTRL, (u16)(pscr | E1K_BME1000_PSCR_DOWNSHIFT));
    if (r == E1K_OK && phy_id == E1K_BME1000_E_PHY_ID_R2) {
        r = phy_write_page0(hw, 29, 0x0003);
        if (r == E1K_OK)
            r = phy_write_page0(hw, 30, 0x0000);
    }
    if (r == E1K_OK)
        r = phy_commit(hw);
    return r;
}

static int setup_link_82574(struct e1k_hw *hw)
{
    u32 ctrl = os_rd32(hw, E1K_CTRL);
    u16 anar = E1K_NWAY_AR_SELECTOR, an_bits = 0, gbcr = 0, bmcr;
    unsigned adv;
    int r;

    /* no 802.3x flow control on this family (a deviation, core/design.md
     * "The 82574L"): the pause frame registers are set as
     * e1000_setup_link_generic sets them, pause is neither advertised nor
     * enabled */
    e1k_wr32(hw, E1K_FCAL, E1K_FC_DA_LOW);
    e1k_wr32(hw, E1K_FCAH, E1K_FC_DA_HIGH);
    e1k_wr32(hw, E1K_FCT, E1K_FC_TYPE);
    e1k_wr32(hw, E1K_FCTTV, FC_PAUSE_TIME_82574);
    e1k_wr32(hw, E1K_FCRTL, 0);
    e1k_wr32(hw, E1K_FCRTH, 0);
    ctrl &= ~(E1K_CTRL_RFCE | E1K_CTRL_TFCE | E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX |
              E1K_CTRL_SPD_SEL | E1K_CTRL_FD | E1K_CTRL_ASDE);
    ctrl |= E1K_CTRL_SLU;

    if (E1K_LINK_FORCED(hw)) {
        /* ForceLink: speed and duplex forced, MAC and PHY alike
         * (e1000_phy_force_speed_duplex_setup), taken by the PHY with a
         * software reset (the commit) */
        bmcr = E1K_MII_CR_RESET;
        ctrl |= E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX;
        if (hw->speed_duplex == E1K_SD_100_HALF || hw->speed_duplex == E1K_SD_100_FULL) {
            ctrl |= E1K_CTRL_SPD_100;
            bmcr |= E1K_MII_CR_SPEED_100;
        }
        if (hw->speed_duplex == E1K_SD_10_FULL || hw->speed_duplex == E1K_SD_100_FULL) {
            ctrl |= E1K_CTRL_FD;
            bmcr |= E1K_MII_CR_FULL_DUPLEX;
        }
        e1k_wr32(hw, E1K_CTRL, ctrl);
        r = e1k_phy_write(hw, PHY_ADDR, E1K_PHY_CTRL_REG, bmcr);
        os_log('I', "link forced: CTRL %08x, PHY control %04x", ctrl, bmcr);
        return r;
    }
    /* the modes of SpeedDuplex: all of them but 1000 half (which Intel's
     * code never advertises) for 0, the one mode for 1-5 */
    adv = e1k_autoneg_advertised(hw, &an_bits, &gbcr);
    anar |= an_bits;
    e1k_wr32(hw, E1K_CTRL, ctrl);

    /* autonegotiation (e1000_phy_setup_autoneg, e1000_copper_link_autoneg):
     * the advertisement, then a restart; the result shows in STATUS, which
     * the driver reads after enabling interrupts (QEMU raises no LSC when
     * the link drops for the restart, docs/hw/82574.md section 7) */
    r = e1k_phy_write(hw, PHY_ADDR, E1K_PHY_AUTONEG_ADV, anar);
    if (r == E1K_OK)
        r = e1k_phy_write(hw, PHY_ADDR, E1K_PHY_1000T_CTRL, gbcr);
    if (r == E1K_OK)
        r = e1k_phy_read(hw, PHY_ADDR, E1K_PHY_CTRL_REG, &bmcr);
    if (r != E1K_OK)
        return r;
    bmcr &= (u16)~(E1K_MII_CR_SPEED_100 | E1K_MII_CR_SPEED_1000 | E1K_MII_CR_FULL_DUPLEX |
                   E1K_MII_CR_RESET);
    bmcr |= E1K_MII_CR_AN_ENABLE | E1K_MII_CR_RESTART_AN;
    r = e1k_phy_write(hw, PHY_ADDR, E1K_PHY_CTRL_REG, bmcr);
    os_log(hw->speed_duplex == E1K_SD_AUTO ? 'D' : 'I',
           "autonegotiation (speed/duplex %u, modes %02x): advertising %04x / %04x, PHY "
           "control %04x", hw->speed_duplex, adv, anar, gbcr, bmcr);
    return r;
}

/* e1000_initialize_hw_bits_82571 for the 82574: bits Intel's code sets
 * without naming them, and two errata (docs/hw/82574.md section 2) */
static void hw_bits_82574(struct e1k_hw *hw)
{
    u32 v;

    e1k_wr32(hw, E1K_TXDCTL0, os_rd32(hw, E1K_TXDCTL0) | (1u << 22));
    e1k_wr32(hw, E1K_TXDCTL1, os_rd32(hw, E1K_TXDCTL1) | (1u << 22));
    v = os_rd32(hw, E1K_TARC0);
    v = (v & ~(0xFu << 27)) | (1u << 26);   /* TARC_ERRATA_BIT; bit 10 stays */
    e1k_wr32(hw, E1K_TARC0, v);
    e1k_wr32(hw, E1K_CTRL, os_rd32(hw, E1K_CTRL) & ~(1u << 29));
    v = os_rd32(hw, E1K_CTRL_EXT);
    v = (v & ~(1u << 23)) | (1u << 22);
    e1k_wr32(hw, E1K_CTRL_EXT, v);
    e1k_wr32(hw, E1K_GCR, os_rd32(hw, E1K_GCR) | (1u << 22));
    e1k_wr32(hw, E1K_GCR2, os_rd32(hw, E1K_GCR2) | 1u); /* PCIe completion erratum */
}

static int init_hw_82574(struct e1k_hw *hw)
{
    unsigned i;
    u32 v, phy_id;
    u16 id1 = 0, id2 = 0;
    int r;

    /* the driver has the hardware now (e1000e_get_hw_control) */
    e1k_wr32(hw, E1K_CTRL_EXT, os_rd32(hw, E1K_CTRL_EXT) | E1K_CTRL_EXT_DRV_LOAD);
    hw_bits_82574(hw);

    /* no VLAN filtering */
    for (i = 0; i < E1K_VFTA_REGS; i++)
        e1k_wr32(hw, E1K_VFTA + 4 * i, 0);

    /* receive addresses: ours in RAR0, the others invalid
     * (e1000_init_rx_addrs_generic); the multicast table empty */
    e1k_set_rar0(hw, hw->addr);
    for (i = 1; i < E1K_RAR_ENTRIES_82574; i++) {
        e1k_wr32(hw, E1K_RAL(i), 0);
        e1k_wr32(hw, E1K_RAH(i), 0);
    }
    e1k_clear_mta(hw);

    /* the copper link (e1000_setup_copper_link_82571): the M88 path */
    r = e1k_phy_read(hw, PHY_ADDR, E1K_PHY_ID1, &id1);
    if (r == E1K_OK) {
        os_udelay(20);
        r = e1k_phy_read(hw, PHY_ADDR, E1K_PHY_ID2, &id2);
    }
    if (r != E1K_OK)
        return r;
    phy_id = ((u32)id1 << 16) | id2;
    if (phy_id != E1K_BME1000_E_PHY_ID_R2)
        os_log('W', "PHY id %08x, expected %08x (BME1000 R2)", phy_id,
               E1K_BME1000_E_PHY_ID_R2);
    else
        os_log('I', "PHY id %08x", phy_id);
    e1k_wr32(hw, E1K_CTRL, (os_rd32(hw, E1K_CTRL) | E1K_CTRL_SLU) &
                          ~(E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX));
    r = phy_setup_m88(hw, phy_id);
    if (r == E1K_OK)
        r = setup_link_82574(hw);
    if (r != E1K_OK)
        return r;

    /* transmit descriptor write-back: one descriptor at a time, counted
     * in descriptors */
    v = os_rd32(hw, E1K_TXDCTL0);
    v = (v & ~E1K_TXDCTL_WTHRESH_MASK) | E1K_TXDCTL_FULL_TX_DESC_WB | E1K_TXDCTL_COUNT_DESC;
    e1k_wr32(hw, E1K_TXDCTL0, v);

    e1k_stats_clear_hw(hw);
    return E1K_OK;
}

static void link_change_82574(struct e1k_hw *hw)
{
    (void)hw;
}

static void release_82574(struct e1k_hw *hw)
{
    e1k_wr32(hw, E1K_CTRL_EXT, os_rd32(hw, E1K_CTRL_EXT) & ~E1K_CTRL_EXT_DRV_LOAD);
}

const struct e1k_hw_ops e1k_ops_82574 = {
    "82574",
    reset_82574,
    read_mac_addr_82574,
    init_hw_82574,
    setup_link_82574,
    link_change_82574,
    release_82574,
};
