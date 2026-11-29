/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_82574.c - core/hw.c and core/hw/82574.c against the register
 * model: family selection, the reset and init sequences in order, the MAC
 * address, link set-up, MDIC and every timeout (make test) */
#include <string.h>
#include "e1k.h"
#include "os.h"
#include "model.h"
#include "check.h"

static struct e1k_hw hw;
static const u8 mac[6] = { 0x52, 0x54, 0x00, 0xe1, 0x00, 0x01 };

static void fresh(void)
{
    model_power_on(mac);
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
}

/* index of the n-th (0-based) write to reg */
static int nth_write(u32 reg, unsigned n)
{
    unsigned i;

    for (i = 0; i < M.ntrace; i++)
        if (M.trace[i].reg == reg && n-- == 0)
            return (int)i;
    return -1;
}

static void test_attach(void)
{
    model_power_on(mac);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    CHECK_EQ(hw.family, E1K_FAMILY_82574);
    CHECK_EQ(hw.ims, E1K_ICR_MASK_USED);
    CHECK(strcmp(e1k_family_name(hw.family), "82574") == 0);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1502), E1K_OK); /* test_pch2.c covers it */
    CHECK_EQ(hw.family, E1K_FAMILY_PCH2);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1503), E1K_OK);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x100E), E1K_ERR_UNSUPPORTED);
    CHECK_EQ(e1k_hw_attach(&hw, 0x10EC, 0x8139), E1K_ERR_UNSUPPORTED);
    CHECK_EQ(hw.ops, 0);
}

static void test_reset_sequence(void)
{
    int gio, imc, rctl, tctl, own, rst, rel, imc2;
    unsigned long long t0;

    fresh();
    model_set_link(1, 1000, 1);
    os_wr32(&hw, E1K_RCTL, E1K_RCTL_EN);
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    gio = model_trace_find(0, E1K_CTRL, E1K_CTRL_GIO_MASTER_DISABLE, E1K_CTRL_GIO_MASTER_DISABLE);
    imc = model_trace_find(0, E1K_IMC, ~0u, 0xFFFFFFFFu);
    rctl = model_trace_find(0, E1K_RCTL, ~0u, 0);
    tctl = model_trace_find(0, E1K_TCTL, E1K_TCTL_EN, 0);
    own = model_trace_find(0, E1K_EXTCNF_CTRL, E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP,
                           E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP);
    rst = model_trace_find(0, E1K_CTRL, E1K_CTRL_RST, E1K_CTRL_RST);
    rel = model_trace_find(rst, E1K_EXTCNF_CTRL, E1K_EXTCNF_CTRL_MDIO_SW_OWNERSHIP, 0);
    imc2 = model_trace_find(rst, E1K_IMC, ~0u, 0xFFFFFFFFu);
    CHECK(gio >= 0);
    CHECK(gio < imc);
    CHECK(imc < rctl);
    CHECK(rctl < tctl);
    CHECK(tctl < own);
    CHECK(own < rst);
    CHECK(rst < rel);
    CHECK(rel < imc2);
    CHECK_EQ(M.resets, 1);
    CHECK(M.now_us - t0 >= 35000); /* 10 ms drain + 25 ms PHY configuration */
    CHECK(M.now_us - t0 < 100000);
    CHECK_EQ(M.reg[E1K_ICR / 4], 0);
    CHECK_EQ(M.ims, 0);
    CHECK_EQ(M.nlog, 0);
}

static void test_reset_faults(void)
{
    /* master disable stuck: logged, the reset goes on */
    fresh();
    M.gio_stuck = 1;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("GIO_MASTER_ENABLE"));
    CHECK(model_log_has("reg 00008"));
    CHECK_EQ(M.resets, 1);

    /* no NVM auto-read: the reset fails, logged with EECD */
    fresh();
    M.auto_rd_stuck = 1;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_ERR_TIMEOUT);
    CHECK(model_log_has("EECD.AUTO_RD"));
    CHECK(model_log_has("reg 00010"));
}

static void test_mac_addr(void)
{
    static const u8 zero[6] = { 0 };

    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK(memcmp(hw.perm_addr, mac, 6) == 0);
    CHECK(memcmp(hw.addr, mac, 6) == 0);
    CHECK_EQ(model_trace_count(E1K_EERD), 0);

    /* RAR0 not valid: the NVM through EERD */
    fresh();
    M.rar_invalid = 1;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_clear_trace();
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK(memcmp(hw.perm_addr, mac, 6) == 0);
    CHECK_EQ(model_trace_count(E1K_EERD), 3);
    CHECK(model_log_has("NVM"));

    /* and EERD never done */
    fresh();
    M.rar_invalid = 1;
    M.eerd_stuck = 1;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_clear_trace();
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_ERR_NVM);
    CHECK(model_log_has("EERD.DONE"));

    /* an NVM of zeros */
    model_power_on(zero);
    M.rar_invalid = 1;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_ERR_NVM);
}

static void test_init(void)
{
    unsigned i, mta_zero = 0;
    int an;

    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    model_clear_trace();
    hw.speed_duplex = E1K_SD_AUTO;
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK(M.reg[E1K_CTRL_EXT / 4] & E1K_CTRL_EXT_DRV_LOAD);
    CHECK_EQ(model_trace_count(E1K_VFTA), 1);
    CHECK_EQ(model_trace_count(E1K_VFTA + 4 * 127), 1);
    CHECK_EQ(M.reg[E1K_RAL0 / 4], 0xE1005452u);
    CHECK_EQ(M.reg[E1K_RAH0 / 4], 0x0100u | E1K_RAH_AV);
    CHECK_EQ(M.reg[E1K_RAH(1) / 4], 0);
    CHECK_EQ(model_trace_count(E1K_RAH(14)), 1);
    for (i = 0; i < 128; i++)
        mta_zero += model_last_write(E1K_MTA + 4 * i) == 0;
    CHECK_EQ(mta_zero, 128);
    CHECK(M.reg[E1K_CTRL / 4] & E1K_CTRL_SLU);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_RFCE |
                                    E1K_CTRL_TFCE), 0);
    CHECK_EQ(M.phy[E1K_PHY_AUTONEG_ADV], 0x01E1);
    CHECK_EQ(M.phy[E1K_PHY_1000T_CTRL], 0x0200);
    /* autonegotiation restarted after the advertisement */
    an = model_trace_find(0, E1K_MDIC, 0x0FFF0000u | E1K_MII_CR_RESTART_AN | E1K_MII_CR_AN_ENABLE,
                          E1K_MDIC_OP_WRITE | (1u << E1K_MDIC_PHY_SHIFT) |
                          E1K_MII_CR_RESTART_AN | E1K_MII_CR_AN_ENABLE);
    CHECK(an > model_trace_find(0, E1K_MDIC, 0x0FFF0000u,
                                E1K_MDIC_OP_WRITE | (1u << E1K_MDIC_PHY_SHIFT) |
                                (E1K_PHY_1000T_CTRL << E1K_MDIC_REG_SHIFT)));
    CHECK(M.phy[E1K_PHY_CTRL_REG] & E1K_MII_CR_AN_ENABLE);
    CHECK_EQ(M.reg[E1K_TXDCTL0 / 4] & (E1K_TXDCTL_WTHRESH_MASK | E1K_TXDCTL_GRAN),
             (1u << 16) | E1K_TXDCTL_GRAN);
    CHECK(model_log_has("PHY id 01410cb1"));
    /* the M88 path: MDI/MDI-X auto, downshift on, committed */
    CHECK_EQ(M.phy[E1K_M88_PHY_SPEC_CTRL] & 0x0862, 0x0860);
    CHECK_EQ(M.phy[29], 3);
    CHECK(model_trace_find(0, E1K_MDIC, 0x0FFF0000u | E1K_MII_CR_RESET,
                           E1K_MDIC_OP_WRITE | (1u << E1K_MDIC_PHY_SHIFT) | E1K_MII_CR_RESET) <
          an);
    /* the 82574's fixed bits (e1000_initialize_hw_bits_82571) */
    CHECK_EQ(M.reg[E1K_TARC0 / 4], 0x403u | (1u << 26));
    CHECK(M.reg[E1K_TXDCTL1 / 4] & (1u << 22));
    CHECK_EQ(M.reg[E1K_CTRL_EXT / 4] & (3u << 22), 1u << 22);
    CHECK(M.reg[E1K_GCR / 4] & (1u << 22));
    CHECK_EQ(M.reg[E1K_GCR2 / 4] & 1, 1);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (1u << 29), 0);

    /* SpeedDuplex 0-5: autonegotiation advertising the setting's modes
     * (0.4, 0.9 exact, no pause, no 1000 half), restarted after the
     * advertisement, nothing forced on the MAC */
    {
        static const struct {
            unsigned sd;
            u16 anar, gbcr;
        } c[] = {
            { E1K_SD_AUTO, 0x01E1, 0x0200 },
            { E1K_SD_10_HALF, 0x0021, 0x0000 },
            { E1K_SD_10_FULL, 0x0041, 0x0000 },
            { E1K_SD_100_HALF, 0x0081, 0x0000 },
            { E1K_SD_100_FULL, 0x0101, 0x0000 },
            { E1K_SD_1000_FULL, 0x0001, 0x0200 },
        };
        const u32 an_mask = 0x0FFF0000u | E1K_MII_CR_RESTART_AN | E1K_MII_CR_AN_ENABLE;
        const u32 an_want = E1K_MDIC_OP_WRITE | (1u << E1K_MDIC_PHY_SHIFT) |
                            E1K_MII_CR_RESTART_AN | E1K_MII_CR_AN_ENABLE;
        unsigned i;

        for (i = 0; i < sizeof c / sizeof c[0]; i++) {
            int gb_w;

            model_clear_trace();
            hw.speed_duplex = c[i].sd;
            CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
            CHECK_EQ(M.phy[E1K_PHY_AUTONEG_ADV], c[i].anar);
            CHECK_EQ(M.phy[E1K_PHY_1000T_CTRL], c[i].gbcr);
            CHECK(M.phy[E1K_PHY_CTRL_REG] & E1K_MII_CR_AN_ENABLE);
            CHECK_EQ(M.phy[E1K_PHY_CTRL_REG] & E1K_MII_CR_RESET, 0);
            CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_SPD_SEL |
                                            E1K_CTRL_FD | E1K_CTRL_ASDE | E1K_CTRL_RFCE |
                                            E1K_CTRL_TFCE), 0);
            CHECK(M.reg[E1K_CTRL / 4] & E1K_CTRL_SLU);
            gb_w = model_trace_find(0, E1K_MDIC, 0x0FFF0000u,
                                    E1K_MDIC_OP_WRITE | (1u << E1K_MDIC_PHY_SHIFT) |
                                    (E1K_PHY_1000T_CTRL << E1K_MDIC_REG_SHIFT));
            CHECK(gb_w >= 0);
            CHECK(model_trace_find(gb_w, E1K_MDIC, an_mask, an_want) > gb_w);
            CHECK(!model_log_has("link forced"));
        }
    }

    /* ForceLink: SpeedDuplex 1-4 forced, autonegotiation off */
    hw.force_link = 1;
    model_clear_trace();
    hw.speed_duplex = E1K_SD_100_FULL;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_SPD_SEL |
                                    E1K_CTRL_FD | E1K_CTRL_ASDE),
             E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_SPD_100 | E1K_CTRL_FD);
    CHECK_EQ(M.phy[E1K_PHY_CTRL_REG], E1K_MII_CR_SPEED_100 | E1K_MII_CR_FULL_DUPLEX);
    CHECK(model_trace_find(0, E1K_MDIC, E1K_MII_CR_RESET, E1K_MII_CR_RESET) >= 0);
    CHECK(model_log_has("link forced"));

    /* forced 10 half */
    hw.speed_duplex = E1K_SD_10_HALF;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_SPD_SEL | E1K_CTRL_FD), E1K_CTRL_SPD_10);
    CHECK_EQ(M.phy[E1K_PHY_CTRL_REG], 0);

    /* ForceLink with 1000 full: cannot be forced, autonegotiation as without */
    hw.speed_duplex = E1K_SD_1000_FULL;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(M.phy[E1K_PHY_AUTONEG_ADV], E1K_NWAY_AR_SELECTOR);
    CHECK_EQ(M.phy[E1K_PHY_1000T_CTRL], E1K_CR_1000T_FD_CAPS);
    CHECK(M.phy[E1K_PHY_CTRL_REG] & E1K_MII_CR_AN_ENABLE);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX), 0);
    hw.force_link = 0;
    hw.speed_duplex = E1K_SD_AUTO;
}

static void test_mdic(void)
{
    u16 v = 0;
    unsigned long long t0;

    fresh();
    CHECK_EQ(e1k_phy_read(&hw, 1, E1K_PHY_ID1, &v), E1K_OK);
    CHECK_EQ(v, 0x0141);
    CHECK_EQ(e1k_phy_write(&hw, 1, E1K_PHY_AUTONEG_ADV, 0x0123), E1K_OK);
    CHECK_EQ(M.phy[E1K_PHY_AUTONEG_ADV], 0x0123);
    /* the error bit */
    model_clear_trace();
    CHECK_EQ(e1k_phy_read(&hw, 2, E1K_PHY_ID1, &v), E1K_ERR_PHY);
    CHECK(model_log_has("MDIC error"));
    /* never ready: a timeout of about 96 ms, logged with MDIC */
    M.mdic_stuck = 1;
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(e1k_phy_read(&hw, 1, E1K_PHY_ID1, &v), E1K_ERR_PHY);
    CHECK(M.now_us - t0 >= 96000);
    CHECK(M.now_us - t0 < 100000);
    CHECK(model_log_has("MDIC ready"));
    CHECK(model_log_has("MDIC 0822"));
    /* and init fails with it */
    CHECK_EQ(e1k_hw_init(&hw), E1K_ERR_PHY);
    CHECK_EQ(e1k_phy_read(&hw, 1, 32, &v), E1K_ERR_PARAM);
}

static void test_stop(void)
{
    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    e1k_irq_enable(&hw);
    os_wr32(&hw, E1K_RCTL, E1K_RCTL_EN);
    model_clear_trace();
    e1k_hw_stop(&hw);
    CHECK_EQ(M.ims, 0);
    CHECK(nth_write(E1K_IMC, 0) < nth_write(E1K_RCTL, 0));
    CHECK(nth_write(E1K_RCTL, 0) < model_trace_find(0, E1K_CTRL, E1K_CTRL_RST, E1K_CTRL_RST));
    CHECK_EQ(M.resets, 2);
    CHECK_EQ(M.reg[E1K_CTRL_EXT / 4] & E1K_CTRL_EXT_DRV_LOAD, 0);
    CHECK_EQ(M.reg[E1K_RCTL / 4], 0);
}

/* the PCI power state at MiniportInitialize (core/pci.c), generic */
static void test_pci_power_up(void)
{
    fresh();
    model_clear_trace();
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK(model_log_has("PCI power management at c8: PMC c823 PMCSR 0000 (D0)"));
    CHECK_EQ(M.ntrace, 0);

    /* D3hot with new resources: D0, the function reset, the header back */
    os_wr32(&hw, E1K_RCTL, E1K_RCTL_EN);
    model_pci_write(MODEL_PCI_PM + E1K_PCI_PM_PMCSR, 3, 2);
    model_pci_write(0x10, 0x10020000u, 4);
    model_clear_trace();
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK_EQ(M.pm_state, 0);
    CHECK_EQ(M.d0_resets, 1);
    CHECK_EQ(M.reg[E1K_RCTL / 4], 0);
    CHECK_EQ(model_pci_read32(0x10), 0x10020000u);
    CHECK_EQ(model_pci_read32(0x14), 0xFEBA0000u);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    CHECK(model_log_has("D3 -> D0, PMCSR 0000 after 10 ms"));

    /* No_Soft_Reset: D0 without a reset, nothing to restore */
    M.no_soft_reset = 1;
    model_pci_write(MODEL_PCI_PM + E1K_PCI_PM_PMCSR, 3, 2);
    M.nlog = 0;
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK_EQ(M.d0_resets, 1);
    CHECK(!model_log_has("restored"));
    CHECK_EQ(e1k_pci_pm_reset(&hw), E1K_ERR_UNSUPPORTED);

    /* no capability list: taken to be in D0 */
    fresh();
    M.cfg[E1K_PCI_STATUS] = 0;
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK(model_log_has("no power management capability"));
    CHECK_EQ(e1k_pci_pm_reset(&hw), E1K_ERR_UNSUPPORTED);
}

/* another device inside BAR0 (core/design.md section 2, "Another decoder
 * in a BAR"): seen only with our decoding off, before any register write */
static void test_pci_bar_check(void)
{
    unsigned i, writes = 0;

    fresh();
    model_clear_trace();
    M.nlog = 0;
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_OK);
    CHECK_EQ(M.decode_off_reads, 32);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    CHECK(model_log_has("nothing else answers in BAR0 feb80000 (32 pages)"));

    /* a Q77 board after a disable and enable: BAR0 at f0000000, where a
     * device Windows does not know answers in the first page */
    model_pci_write(0x10, 0xF0000000u, 4);
    M.foreign_on = 1;
    M.foreign_page = 0;
    M.foreign_val = 0xE500BA01u;
    M.decode_off_reads = 0;
    model_clear_trace();
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_ERR_CONFLICT);
    CHECK_EQ(M.decode_off_reads, 32);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    CHECK(model_log_has("BAR0 f0000000 overlaps another device: with our decoding off "
                        "f0000000 reads e500ba01 (1 of 32 pages answer)"));
    for (i = 0; i < M.ntrace; i++)
        if (M.trace[i].reg < MODEL_PCI_TRACE)
            writes++;
    CHECK_EQ(writes, 0);
    /* with decoding on the adapter's own registers answer */
    CHECK(os_rd32(&hw, E1K_CTRL) != 0xE500BA01u);

    /* a device further in, and one that reads 0 (taken as no one) */
    M.foreign_page = 31;
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_ERR_CONFLICT);
    CHECK(model_log_has("f001f000 reads e500ba01"));
    M.foreign_val = 0;
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_OK);
    M.foreign_on = 0;
}

int main(void)
{
    test_attach();
    test_reset_sequence();
    test_reset_faults();
    test_mac_addr();
    test_init();
    test_mdic();
    test_stop();
    test_pci_power_up();
    test_pci_bar_check();
    return check_done("test_82574");
}
