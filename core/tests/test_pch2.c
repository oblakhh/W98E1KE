/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_pch2.c - core/hw/pch2*.c against the pch2 register model: the
 * probe, reset, init and link-up sequences in the order docs/hw/pch2.md
 * prescribes, the software flag and its timeouts, the PHY-inaccessible
 * path with the LANPHYPC toggle, the NVM in the flash (read only), EEE
 * off, the RCTL.SECRC order, K1 by speed, forced speed and duplex, halt
 * (make test) */
#include <string.h>
#include "e1k.h"
#include "os.h"
#include "model.h"
#include "model_pch2.h"
#include "hw/pch2.h"
#include "check.h"

static struct e1k_hw hw;
static const u8 mac[6] = { 0x00, 0x1b, 0x21, 0x12, 0x34, 0x56 };
static volatile unsigned char fake_bar1;

static void fresh(void)
{
    model_pch2_power_on(mac);
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1502), E1K_OK);
    hw.bar1 = &fake_bar1;
    hw.speed_duplex = E1K_SD_AUTO;
}

/* index of the n-th (0-based) traced write to reg with (val & mask) == want */
static int nth(u32 reg, u32 mask, u32 want, unsigned n)
{
    int i = -1;

    do
        i = model_trace_find(i + 1, reg, mask, want);
    while (i >= 0 && n-- > 0);
    return i;
}

/* the MDIC write of a PHY register write (any page) with this value */
static int mdic_write_of(int from, unsigned reg, u16 val)
{
    return model_trace_find(from, E1K_MDIC, 0x0C1FFFFFu,
                            E1K_MDIC_OP_WRITE | ((u32)reg << E1K_MDIC_REG_SHIFT) | val);
}

/* the index of the write of the page select for page */
static int page_select(int from, unsigned page)
{
    return mdic_write_of(from, 31, (u16)(page << 5));
}

static void bring_up(void)
{
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
}

static void never_violated(void)
{
    CHECK_EQ(P.writes_during_pcim2pci, 0);
    CHECK_EQ(P.unlocked_access, 0);
    CHECK_EQ(P.phy_resets_blocked, 0);
    CHECK_EQ(P.flash_writes, 0);
    CHECK_EQ(P.page_errors, 0);
    CHECK_EQ(hw.pch2.flag_held, 0);
    CHECK_EQ(P.sw_flag, 0);
}

/* ---- identification ------------------------------------------------------------ */

static void test_attach(void)
{
    model_pch2_power_on(mac);
    memset(&hw, 0, sizeof hw);
    model_clear_trace();
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1502), E1K_OK);
    CHECK_EQ(hw.family, E1K_FAMILY_PCH2);
    CHECK_EQ(hw.mta_regs, 32);
    CHECK(model_log_has("82579LM"));
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1503), E1K_OK);
    CHECK(model_log_has("82579V"));
    CHECK(strcmp(hw.ops->name, "pch2") == 0);
    CHECK_EQ(M.ntrace, 0); /* attach touches no register: BAR0 is not mapped yet */

    /* without BAR1 the first reset fails before touching the PHY */
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_ERR_NVM);
    CHECK(model_log_has("BAR1"));
    CHECK_EQ(P.mdic_ops, 0);
    CHECK_EQ(M.resets, 0);
}

/* ---- the probe and the reset in order ---------------------------------------------- */

static void test_probe_and_reset(void)
{
    int gate, flag, id, phy_rst, cfg, ungate, pba, gio, imc, rctl, tctl, gate2, flag2, rst,
        fext3, slow, mse, ungate2, lpi, imc2, kab;
    unsigned long long t0;

    fresh();
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(hw.pch2.probed);
    CHECK_EQ(hw.pch2.phy_id, PCH2_PHY_ID_82579);
    CHECK(model_log_has("PHY id 01540090 (82579)"));
    CHECK(model_log_has("GFPREG 00020001"));
    CHECK(model_log_has("FWSM 00000040"));
    CHECK_EQ(hw.pch2.flash_base, 0x1000);
    CHECK_EQ(hw.pch2.bank_words, 2048);

    /* probe (docs/hw/pch2.md section 5.1): gate, flag, the ID read, the
     * generic PHY reset, LAN_INIT_DONE cleared, ungate 10 ms later */
    gate = model_trace_find(0, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_GATE_PHY_CFG,
                            PCH2_EXTCNF_CTRL_GATE_PHY_CFG);
    flag = model_trace_find(gate, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_SWFLAG,
                            PCH2_EXTCNF_CTRL_SWFLAG);
    id = model_trace_find(flag, E1K_MDIC, 0x0C1F0000u, E1K_MDIC_OP_READ | (2u << 16));
    phy_rst = model_trace_find(id, E1K_CTRL, E1K_CTRL_PHY_RST | E1K_CTRL_RST, E1K_CTRL_PHY_RST);
    cfg = model_trace_find(phy_rst, E1K_STATUS, PCH2_STATUS_LAN_INIT_DONE, 0);
    ungate = model_trace_find(cfg, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_GATE_PHY_CFG, 0);
    CHECK(gate >= 0);
    CHECK(gate < flag);
    CHECK(flag < id);
    CHECK(id < phy_rst);
    CHECK(phy_rst < cfg);
    CHECK(cfg < ungate);
    CHECK(M.trace[ungate].t - M.trace[cfg].t >= 10000);
    /* the PHY reset pulse: 100 us, under the flag, gated */
    CHECK(M.trace[phy_rst + 1].reg == E1K_CTRL);
    CHECK_EQ(M.trace[phy_rst + 1].val & E1K_CTRL_PHY_RST, 0);
    CHECK(M.trace[phy_rst + 1].t - M.trace[phy_rst].t >= 100);
    CHECK_EQ(P.toggles, 0);

    /* the MAC reset (section 7) */
    pba = model_trace_find(ungate, E1K_PBA, ~0u, 26);
    gio = model_trace_find(pba, E1K_CTRL, E1K_CTRL_GIO_MASTER_DISABLE,
                           E1K_CTRL_GIO_MASTER_DISABLE);
    imc = model_trace_find(gio, E1K_IMC, ~0u, ~0u);
    rctl = model_trace_find(imc, E1K_RCTL, ~0u, 0);
    tctl = model_trace_find(rctl, E1K_TCTL, ~0u, E1K_TCTL_PSP);
    gate2 = model_trace_find(tctl, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_GATE_PHY_CFG,
                             PCH2_EXTCNF_CTRL_GATE_PHY_CFG);
    flag2 = model_trace_find(gate2, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_SWFLAG,
                             PCH2_EXTCNF_CTRL_SWFLAG);
    rst = model_trace_find(flag2, E1K_CTRL, E1K_CTRL_RST | E1K_CTRL_PHY_RST,
                           E1K_CTRL_RST | E1K_CTRL_PHY_RST);
    fext3 = model_trace_find(rst, PCH2_FEXTNVM3, PCH2_FEXTNVM3_PHY_CFG_COUNTER_MASK,
                             PCH2_FEXTNVM3_PHY_CFG_COUNTER_50MSEC);
    /* post-PHY-reset (section 5.7): slow mode first, MSE, ungate, LPI timer */
    slow = mdic_write_of(fext3, 16, PCH2_HV_KMRN_MDIO_SLOW);
    mse = mdic_write_of(slow, 16, PCH2_EMI_MSE_THRESHOLD);
    ungate2 = model_trace_find(mse, E1K_EXTCNF_CTRL, PCH2_EXTCNF_CTRL_GATE_PHY_CFG, 0);
    lpi = mdic_write_of(ungate2, 16, PCH2_EMI_LPI_UPDATE_TIMER);
    imc2 = model_trace_find(lpi, E1K_IMC, ~0u, ~0u);
    kab = model_trace_find(imc2, PCH2_KABGTXD, PCH2_KABGTXD_BGSQLBIAS, PCH2_KABGTXD_BGSQLBIAS);
    CHECK(pba > 0);
    CHECK(pba < gio);
    CHECK(gio < imc);
    CHECK(imc < rctl);
    CHECK(rctl < tctl);
    CHECK(tctl < gate2);
    CHECK(gate2 < flag2);
    CHECK(flag2 < rst);
    CHECK(rst < fext3);
    CHECK(M.trace[fext3].t - M.trace[rst].t >= 20000); /* 20 ms after the reset */
    CHECK(fext3 < slow);
    CHECK(slow < mse);
    CHECK(mse < ungate2);
    CHECK(ungate2 < lpi);
    CHECK(lpi < imc2);
    CHECK(imc2 < kab);
    CHECK(M.trace[mse + 1].reg == E1K_MDIC); /* MSE threshold 0x0034 */
    CHECK_EQ(P.emi[PCH2_EMI_MSE_THRESHOLD], 0x0034);
    CHECK_EQ(P.emi[PCH2_EMI_MSE_LINK_DOWN], 0x0005);
    CHECK_EQ(P.emi[PCH2_EMI_LPI_UPDATE_TIMER], 0x1387);
    CHECK(MP_PHY(769, 16) & PCH2_HV_KMRN_MDIO_SLOW);
    CHECK_EQ(MP_PHY(769, 17) & PCH2_BM_WUC_HOST_WU_BIT, 0);
    CHECK_EQ(M.reg[E1K_EXTCNF_CTRL / 4] & PCH2_EXTCNF_CTRL_GATE_PHY_CFG, 0);
    CHECK_EQ(M.resets, 1);
    CHECK_EQ(P.phy_resets, 2);
    CHECK_EQ(P.phy_resets_gated, 2);
    CHECK_EQ(M.reg[E1K_ICR / 4], 0);
    CHECK_EQ(M.ims, 0);
    /* every MDIC transaction is followed by 100 us */
    CHECK(M.now_us - t0 > 100ull * P.mdic_ops);
    CHECK(M.now_us - t0 < 1000000);
    never_violated();

    /* a second reset: no probe again */
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(!model_log_has("GFPREG"));
    CHECK_EQ(M.resets, 2);
    never_violated();
}

/* ---- the software flag -------------------------------------------------------------- */

static void test_swflag(void)
{
    unsigned long long t0;

    /* the flag stays set (someone holds it): 100 ms, logged with both
     * registers */
    fresh();
    P.swflag_stuck = 1;
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(pch2_swflag_get(&hw, PCH2_SWFLAG_FREE_MS, PCH2_SWFLAG_SET_MS), E1K_ERR_TIMEOUT);
    CHECK(M.now_us - t0 >= 100000);
    CHECK(M.now_us - t0 < 110000);
    CHECK(model_log_has("already locked"));
    CHECK(model_log_has("EXTCNF_CTRL 00000020 FWSM 00000040"));
    CHECK_EQ(hw.pch2.flag_held, 0);
    CHECK_EQ(hw.pch2.flag_timeouts, 1);

    /* firmware has it: the set does not stick for 1 s, logged, the write
     * taken back */
    fresh();
    P.fw_flag_until_us = ~0ull;
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(pch2_swflag_get(&hw, PCH2_SWFLAG_FREE_MS, PCH2_SWFLAG_SET_MS), E1K_ERR_TIMEOUT);
    CHECK(M.now_us - t0 >= 1000000);
    CHECK(M.now_us - t0 < 1010000);
    CHECK(model_log_has("firmware or hardware has it"));
    CHECK(model_log_has("FWSM"));
    CHECK_EQ(model_last_write(E1K_EXTCNF_CTRL) & PCH2_EXTCNF_CTRL_SWFLAG, 0);

    /* firmware lets go after 30 ms: the long wait gets it */
    fresh();
    P.fw_flag_until_us = M.now_us + 30000;
    CHECK_EQ(pch2_acquire(&hw), E1K_OK);
    CHECK(hw.pch2.flag_held);
    CHECK_EQ(pch2_swflag_get(&hw, 1, 1), E1K_ERR_PARAM); /* taken twice */
    pch2_swflag_put(&hw);
    CHECK_EQ(P.sw_flag, 0);
    /* released when nobody held it: logged */
    model_clear_trace();
    pch2_swflag_put(&hw);
    CHECK(model_log_has("released unexpectedly"));

    /* a PHY access without the flag is refused (a bug guard) */
    {
        u16 v = 0;
        fresh();
        model_clear_trace();
        CHECK_EQ(pch2_phy_rd_locked(&hw, PCH2_PHY_REG(0, 2), &v), E1K_ERR_PARAM);
        CHECK(model_log_has("without the software flag"));
        CHECK_EQ(P.mdic_ops, 0);
        /* the wake-up page and the debug pages are not used */
        CHECK_EQ(pch2_phy_rd(&hw, PCH2_PHY_REG(800, 1), &v), E1K_ERR_PARAM);
        CHECK_EQ(pch2_phy_rd(&hw, PCH2_PHY_REG(1, 17), &v), E1K_ERR_PARAM);
        /* page 768 is page 0: registers above 15 select page 0 */
        model_clear_trace();
        CHECK_EQ(pch2_phy_wr(&hw, PCH2_HV_OEM_BITS, 0x0123), E1K_OK);
        CHECK(page_select(0, 0) >= 0);
        CHECK_EQ(MP_PHY(768, 25), 0x0123);
        CHECK_EQ(M.trace[nth(E1K_MDIC, 0, 0, 1)].val >> E1K_MDIC_PHY_SHIFT & 31,
                 PCH2_PHY_ADDR_PORT);
        /* page 0 is at PHY address 2 */
        model_clear_trace();
        CHECK_EQ(pch2_phy_wr(&hw, PCH2_I82577_CFG_REG, 0x0456), E1K_OK);
        CHECK_EQ(MP_PHY(0, 22), 0x0456);
        CHECK_EQ(M.trace[nth(E1K_MDIC, 0, 0, 1)].val >> E1K_MDIC_PHY_SHIFT & 31,
                 PCH2_PHY_ADDR_PHY);
        /* registers 0-15 need no page */
        model_clear_trace();
        CHECK_EQ(pch2_phy_rd(&hw, PCH2_PHY_REG(0, 2), &v), E1K_OK);
        CHECK_EQ(v, 0x0154);
        CHECK_EQ(model_trace_count(E1K_MDIC), 1);
        never_violated();
    }
}

/* ---- the PHY inaccessible: slow mode, LANPHYPC ---------------------------------------- */

static void test_phy_power_on(void)
{
    int ovr, rel, rst;

    /* in SMBus mode: MDIC errors, slow mode fails, the toggle brings it
     * back, then the PHY reset */
    fresh();
    P.phy_accessible = 0;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(P.toggles, 1);
    CHECK(model_log_has("trying MDIO slow mode"));
    CHECK(model_log_has("LANPHYPC toggled"));
    ovr = model_trace_find(0, E1K_CTRL, E1K_CTRL_LANPHYPC_OVERRIDE | E1K_CTRL_LANPHYPC_VALUE,
                           E1K_CTRL_LANPHYPC_OVERRIDE);
    rel = model_trace_find(ovr, E1K_CTRL, E1K_CTRL_LANPHYPC_OVERRIDE, 0);
    rst = model_trace_find(rel, E1K_CTRL, E1K_CTRL_PHY_RST, E1K_CTRL_PHY_RST);
    CHECK(ovr >= 0);
    CHECK(model_trace_find(0, PCH2_FEXTNVM3, PCH2_FEXTNVM3_PHY_CFG_COUNTER_MASK,
                           PCH2_FEXTNVM3_PHY_CFG_COUNTER_50MSEC) < ovr);
    CHECK(M.trace[rel].t - M.trace[ovr].t >= 1000);      /* override held 1 ms */
    CHECK(M.trace[rst].t - M.trace[rel].t >= 50000);     /* 50 ms for the PHY */
    CHECK_EQ(hw.pch2.phy_id, PCH2_PHY_ID_82579);
    never_violated();

    /* dead: the toggle does not help; the probe fails, logged */
    fresh();
    P.phy_accessible = 0;
    P.phy_dead = 1;
    model_clear_trace();
    CHECK(e1k_hw_reset(&hw) != E1K_OK);
    CHECK_EQ(P.toggles, 1);
    CHECK(model_log_has("MDIC error"));
    CHECK(!hw.pch2.probed);
    CHECK_EQ(M.resets, 0);
    never_violated();

    /* inaccessible and the ME blocks the reset: no toggle, no PHY reset,
     * the probe fails after the 300 ms check */
    fresh();
    P.phy_accessible = 0;
    M.reg[E1K_FWSM / 4] = PCH2_FWSM_FW_VALID | (2u << 1);
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_ERR_PHY);
    CHECK_EQ(P.toggles, 0);
    CHECK_EQ(P.phy_resets, 0);
    CHECK(model_log_has("blocked by the ME"));
    CHECK(model_log_has("FW_VALID"));
    CHECK(model_log_has("FWSM 00008004 (RSPCIPHY 0)"));
    /* the ME runs: the gate stays set (left to it) */
    CHECK(M.reg[E1K_EXTCNF_CTRL / 4] & PCH2_EXTCNF_CTRL_GATE_PHY_CFG);
    never_violated();

    /* the PHY needs MDIO slow mode: found by the retry, no toggle */
    fresh();
    P.needs_slow_mode = 1;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(P.toggles, 0);
    CHECK(model_log_has("trying MDIO slow mode"));
    CHECK_EQ(hw.pch2.phy_id, PCH2_PHY_ID_82579);
    never_violated();

    /* an unknown PHY fails the probe */
    fresh();
    MP_PHY(0, 2) = 0x0141;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_ERR_PHY);
    CHECK_EQ(hw.pch2.phy_id, 0x01410090u);
    CHECK(model_log_has("is not an 82579"));
}

/* ---- the ME blocks the PHY reset: never reset it ----------------------------------------- */

static void test_reset_blocked(void)
{
    fresh();
    M.reg[E1K_FWSM / 4] = 0; /* RSPCIPHY 0, FW_VALID 0 */
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(P.phy_resets, 0);
    CHECK_EQ(M.resets, 1);
    CHECK_EQ(model_trace_find(0, E1K_CTRL, E1K_CTRL_PHY_RST, E1K_CTRL_PHY_RST), -1);
    CHECK(model_log_has("PHY reset at start blocked"));
    CHECK(model_log_has("RSPCIPHY 0"));
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK(model_log_has("link set-up left to it"));
    CHECK_EQ(P.toggles, 0);
    never_violated();
    /* halt: a MAC-only reset */
    e1k_hw_stop(&hw);
    CHECK_EQ(P.phy_resets, 0);
    never_violated();
}

/* ---- the NVM: MAC address fallback, banks, flash errors ---------------------------------- */

static void test_nvm(void)
{
    static const u8 other[6] = { 0x00, 0x1b, 0x21, 0xAA, 0xBB, 0xCC };
    u16 w = 0;
    unsigned long long t0;

    /* RAR0 valid: no flash read for the address */
    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    P.flash_cycles = 0;
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK(memcmp(hw.perm_addr, mac, 6) == 0);
    CHECK_EQ(P.flash_cycles, 0);

    /* RAR0 without AV: words 0-2 from the valid bank */
    fresh();
    M.rar_invalid = 1;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_clear_trace();
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK(memcmp(hw.perm_addr, mac, 6) == 0);
    CHECK(model_log_has("reading NVM words 0-2"));
    /* 2-byte read cycles at the region base (bank 0) */
    CHECK(model_trace_find(0, MP_FLASH_TRACE + PCH2_FLASH_FADDR, ~0u, 0x1000) >= 0);
    CHECK(model_trace_find(0, MP_FLASH_TRACE + PCH2_FLASH_FADDR, ~0u, 0x1004) >= 0);
    CHECK(model_trace_find(0, MP_FLASH_TRACE + PCH2_FLASH_HSFCTL,
                           PCH2_HSFCTL_FLDBCOUNT_MASK | PCH2_HSFCTL_FLCYCLE_MASK | 1,
                           (1u << 8) | PCH2_HSFCTL_FLCGO) >= 0);
    never_violated();

    /* bank 1 valid only: the address from bank 1 */
    fresh();
    M.rar_invalid = 1;
    model_pch2_nvm_word(1, 0, (u16)(other[0] | (other[1] << 8)));
    model_pch2_nvm_word(1, 1, (u16)(other[2] | (other[3] << 8)));
    model_pch2_nvm_word(1, 2, (u16)(other[4] | (other[5] << 8)));
    model_pch2_nvm_word(1, PCH2_NVM_FUTURE_INIT_WORD1, PCH2_NVM_FUTURE_INIT_WORD1_VALID_CSUM);
    model_pch2_nvm_valid(1, 1);
    model_pch2_nvm_valid(0, 0);
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK(memcmp(hw.perm_addr, other, 6) == 0);

    /* no valid bank: the PHY configuration check fails the reset */
    fresh();
    model_pch2_nvm_valid(0, 0);
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_ERR_NVM);
    CHECK(model_log_has("no valid NVM bank"));

    /* the NVM's address not unicast */
    fresh();
    M.rar_invalid = 1;
    model_pch2_nvm_word(0, 0, 0x0001);
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_ERR_NVM);

    /* checksum bad and word 0x19 bit 6 clear: logged, nothing written */
    fresh();
    model_pch2_nvm_word(0, PCH2_NVM_FUTURE_INIT_WORD1, 0);
    model_pch2_nvm_word(0, 0x30, 0x1234);
    P.flash[MP_REGION_BASE + 0x30 * 2] ^= 0xFF; /* break the sum */
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("checksum-valid bit 6 clear"));
    CHECK(model_log_has("expected baba"));
    CHECK_EQ(P.flash_writes, 0);

    /* FLCERR twice: the cycle is repeated */
    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    P.flash_err_n = 2;
    P.flash_cycles = 0;
    CHECK_EQ(pch2_nvm_read(&hw, 2, 1, &w), E1K_OK);
    CHECK_EQ(w, (u16)(mac[4] | (mac[5] << 8)));
    CHECK_EQ(P.flash_err_n, 0);
    /* FLCERR on every try: 11 tries, logged with HSFSTS */
    P.flash_err_n = 100;
    model_clear_trace();
    CHECK(pch2_nvm_read(&hw, 2, 1, &w) != E1K_OK);
    CHECK(model_log_has("failed after"));
    CHECK(model_log_has("HSFSTS"));
    P.flash_err_n = 0;

    /* no flash descriptor: refused */
    P.flash_no_fdv = 1;
    model_clear_trace();
    CHECK(pch2_nvm_read(&hw, 2, 1, &w) != E1K_OK);
    CHECK(model_log_has("descriptor not valid"));
    P.flash_no_fdv = 0;

    /* a cycle that never ends (the ME on the flash): 10 s, logged */
    P.flash_busy = 1;
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(pch2_nvm_bank(&hw, (u32 *)&t0), E1K_ERR_TIMEOUT);
    CHECK(model_log_has("flash controller"));
    P.flash_busy = 0;
    CHECK_EQ(pch2_nvm_read(&hw, 2048, 1, &w), E1K_ERR_PARAM);
    CHECK_EQ(P.flash_writes, 0);
}

/* ---- init: the hardware bits, filters, link set-up, EEE off, SECRC ----------------------- */

static void test_init(void)
{
    static struct e1k_rx_desc rxd[E1K_RX_RING_SIZE];
    static struct e1k_tx_desc txd[E1K_TX_RING_SIZE];
    static struct e1k_rxq rxq;
    static struct e1k_txq txq;
    int eee_adv, an, jumbo_rctl, last_rctl;
    unsigned i;

    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    MP_PHY(769, 16) &= (u16)~(1u << 13);
    model_clear_trace();
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK(M.reg[E1K_CTRL_EXT / 4] & E1K_CTRL_EXT_DRV_LOAD);
    CHECK(M.reg[E1K_CTRL_EXT / 4] & PCH2_CTRL_EXT_PHYPDEN);
    CHECK(M.reg[E1K_CTRL_EXT / 4] & PCH2_CTRL_EXT_RO_DIS);
    CHECK_EQ(model_last_write(PCH2_WUC), 0);
    CHECK_EQ(model_last_write(PCH2_WUFC), 0);
    CHECK_EQ(M.reg[E1K_RAL0 / 4], 0x12211b00u);
    CHECK_EQ(M.reg[E1K_RAH0 / 4], 0x5634u | E1K_RAH_AV);
    for (i = 0; i < PCH2_SHRA_ENTRIES; i++)
        CHECK_EQ(model_trace_count(PCH2_SHRAH(i)), 1);
    /* the PCH's MTA has 32 registers */
    CHECK_EQ(model_trace_count(E1K_MTA + 4 * 31), 1);
    CHECK_EQ(model_trace_count(E1K_MTA + 4 * 32), 0);
    CHECK_EQ(M.reg[E1K_TARC0 / 4] & 0x0D800000u, 0x0D800000u);
    CHECK_EQ(M.reg[PCH2_TARC1 / 4] & 0x55000000u, 0x55000000u);
    CHECK_EQ(M.reg[E1K_RFCTL / 4] & 0xC0u, 0xC0u);
    CHECK_EQ(M.reg[E1K_TXDCTL0 / 4] & 0x013F003Fu, 0x0101001Fu);
    CHECK_EQ(M.reg[E1K_TXDCTL1 / 4] & 0x013F003Fu, 0x0101001Fu);
    CHECK_EQ(M.reg[E1K_GCR / 4], 0xFFFFFFC0u);
    CHECK_EQ(M.reg[E1K_VET / 4], 0x8100);
    /* the copper set-up: Kumeran timeouts, the 82577 bits */
    CHECK_EQ(P.kmrn[PCH2_KMRN_TIMEOUTS], 0xFFFF);
    CHECK_EQ(P.kmrn[PCH2_KMRN_INBAND_PARAM] & 0x3F, 0x3F);
    CHECK_EQ(MP_PHY(0, 22) & 0x8C00, 0x8C00);
    CHECK_EQ(MP_PHY(0, 18) & 0x0600, 0x0400);
    CHECK(M.reg[E1K_CTRL / 4] & E1K_CTRL_SLU);
    /* flow control off: no pause advertised, the watermarks 0, the
     * 82574's FCAL/FCAH/FCT offsets never written (0x28 is FEXTNVM) */
    CHECK_EQ(MP_PHY(0, 4), 0x01E1);
    CHECK_EQ(MP_PHY(0, 9) & 0x0300, 0x0200);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_RFCE | E1K_CTRL_TFCE | E1K_CTRL_FRCSPD |
                                    E1K_CTRL_FRCDPX), 0);
    CHECK_EQ(model_last_write(E1K_FCRTL), 0);
    CHECK_EQ(model_last_write(E1K_FCRTH), 0);
    CHECK_EQ(model_last_write(E1K_FCTTV), 0xFFFF);
    CHECK_EQ(model_last_write(PCH2_FCRTV_PCH), 0xFFFF);
    CHECK_EQ(MP_PHY(769, 27), 0xFFFF);
    CHECK_EQ(model_trace_count(E1K_FEXTNVM), 0);
    CHECK_EQ(model_trace_count(E1K_FCAH), 0);
    CHECK_EQ(model_trace_count(E1K_FCT), 0);
    /* EEE off before the autonegotiation restart */
    CHECK_EQ(P.emi[PCH2_EMI_EEE_ADVERTISEMENT], 0);
    CHECK_EQ(MP_PHY(772, 20) & PCH2_I82579_LPI_CTRL_ENABLE_MASK, 0);
    CHECK_EQ(P.emi[PCH2_EMI_LPI_PLL_SHUT] & PCH2_EMI_LPI_100_PLL_SHUT, 0);
    eee_adv = mdic_write_of(0, 16, PCH2_EMI_EEE_ADVERTISEMENT);
    an = mdic_write_of(eee_adv, 0, E1K_MII_CR_AN_ENABLE | E1K_MII_CR_RESTART_AN |
                                   E1K_MII_CR_SPEED_1000 | E1K_MII_CR_FULL_DUPLEX);
    CHECK(eee_adv >= 0);
    CHECK(eee_adv < an);
    /* the jumbo workaround with "off": receive path off and on again, the
     * defaults back */
    CHECK(mdic_write_of(0, 20, 1u << 14) >= 0);
    CHECK_EQ(MP_PHY(769, 20) & (1u << 14), 0);
    CHECK(MP_PHY(769, 16) & (1u << 13));
    CHECK_EQ(MP_PHY(776, 20) & 0x0FFC, 8u << 2);
    CHECK_EQ(MP_PHY(776, 23), 0x7E00);
    CHECK_EQ(MP_PHY(770, 17) & (1u << 10), 0);
    CHECK_EQ((P.kmrn[PCH2_KMRN_HD_CTRL] >> 8) & 0xF, 0xB);
    CHECK_EQ(P.kmrn[PCH2_KMRN_CTRL_OFFSET] & 1, 0);
    never_violated();

    /* the receive set-up: the driver's RCTL write comes after the jumbo
     * workaround's, so CRC stripping stays on (docs/hw/pch2.md section 9) */
    memset(&rxq, 0, sizeof rxq);
    memset(&txq, 0, sizeof txq);
    rxq.desc = rxd;
    txq.desc = txd;
    e1k_rx_init(&hw, &rxq);
    e1k_tx_init(&hw, &txq);
    e1k_set_filter(&hw, E1K_FILTER_DIRECTED | E1K_FILTER_BROADCAST);
    jumbo_rctl = model_trace_find(0, E1K_RCTL, E1K_RCTL_SECRC, 0);
    last_rctl = nth(E1K_RCTL, 0, 0, model_trace_count(E1K_RCTL) - 1);
    CHECK(jumbo_rctl >= 0);
    CHECK(jumbo_rctl < last_rctl);
    CHECK(M.trace[last_rctl].val & E1K_RCTL_SECRC);
    CHECK(M.trace[last_rctl].val & E1K_RCTL_EN);
    CHECK(model_trace_find(0, E1K_RFCTL, E1K_RFCTL_EXTEN, E1K_RFCTL_EXTEN) < last_rctl);
    CHECK_EQ(M.reg[E1K_RFCTL / 4] & 0xC0u, 0xC0u); /* the NFS bits kept */

    /* SpeedDuplex 0-5: autonegotiation advertising the setting's modes
     * (0.4 and 0.9 exact: no pause, no 1000 half, 0.9's other bits as the
     * hardware has them), 0.9 written before the restart of 0.0, nothing
     * forced on the MAC, automatic MDI/MDI-X */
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
        const u32 an_bits = E1K_MII_CR_AN_ENABLE | E1K_MII_CR_RESTART_AN;
        unsigned i;

        for (i = 0; i < sizeof c / sizeof c[0]; i++) {
            int gb_w, an_w;

            model_clear_trace();
            M.nlog = 0;
            hw.speed_duplex = c[i].sd;
            CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
            CHECK_EQ(MP_PHY(0, 4), c[i].anar);
            CHECK_EQ(MP_PHY(0, 9), c[i].gbcr);
            CHECK(MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE);
            CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_RFCE |
                                            E1K_CTRL_TFCE), 0);
            CHECK(M.reg[E1K_CTRL / 4] & E1K_CTRL_SLU);
            CHECK_EQ(model_trace_find(0, E1K_CTRL, E1K_CTRL_FRCSPD, E1K_CTRL_FRCSPD), -1);
            CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK,
                     PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX);
            gb_w = mdic_write_of(0, 9, c[i].gbcr);
            an_w = model_trace_find(gb_w, E1K_MDIC, 0x0FFF0000u | an_bits,
                                    E1K_MDIC_OP_WRITE | (2u << E1K_MDIC_PHY_SHIFT) | an_bits);
            CHECK(mdic_write_of(0, 4, c[i].anar) >= 0);
            CHECK(gb_w >= 0);
            CHECK(an_w > gb_w);
            CHECK(!model_log_has("link forced"));
            CHECK(model_log_has("autonegotiation (speed/duplex"));
        }
        /* the diagnosis line shows what is advertised */
        M.nlog = 0;
        e1k_hw_link_diag(&hw, "adv");
        CHECK(model_log_has("0.4 0001 0.9 0200"));
    }

    /* ForceLink: SpeedDuplex 1-4 forced (forced 100 full) */
    hw.force_link = 1;
    model_clear_trace();
    hw.speed_duplex = E1K_SD_100_FULL;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_SPD_SEL |
                                    E1K_CTRL_FD | E1K_CTRL_ASDE),
             E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_SPD_100 | E1K_CTRL_FD);
    CHECK_EQ(MP_PHY(0, 0) & (E1K_MII_CR_AN_ENABLE | E1K_MII_CR_SPEED_100 |
                             E1K_MII_CR_SPEED_1000 | E1K_MII_CR_FULL_DUPLEX),
             E1K_MII_CR_SPEED_100 | E1K_MII_CR_FULL_DUPLEX);
    /* forced 10 half */
    hw.speed_duplex = E1K_SD_10_HALF;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_SPD_SEL | E1K_CTRL_FD), E1K_CTRL_SPD_10);
    CHECK_EQ(MP_PHY(0, 0) & (E1K_MII_CR_AN_ENABLE | E1K_MII_CR_SPEED_100 |
                             E1K_MII_CR_FULL_DUPLEX), 0);
    /* 1000 full cannot be forced: autonegotiation with ForceLink too */
    hw.speed_duplex = E1K_SD_1000_FULL;
    CHECK_EQ(e1k_hw_setup_link(&hw), E1K_OK);
    CHECK_EQ(MP_PHY(0, 4), E1K_NWAY_AR_SELECTOR);
    CHECK_EQ(MP_PHY(0, 9) & 0x0300, 0x0200);
    CHECK(MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX), 0);
    hw.force_link = 0;
    hw.speed_duplex = E1K_SD_AUTO;
    never_violated();
}

/* ---- the multicast table of 32 registers --------------------------------------------------- */

static void test_mta(void)
{
    static const u8 all_hosts[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 };
    static const u8 mdns[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb };
    static const u8 high[6] = { 0x01, 0x00, 0x5e, 0x7f, 0xc0, 0xff };

    /* e1000_hash_mc_addr_generic with 32 registers: bits 47:38 */
    CHECK_EQ(e1k_mta_hash_n(all_hosts, 32), 0x004);
    CHECK_EQ(e1k_mta_hash_n(mdns, 32), 0x3EC);
    CHECK_EQ(e1k_mta_hash_n(high, 32), 0x3FF);
    CHECK_EQ(e1k_mta_hash_n(all_hosts, 128), e1k_mta_hash(all_hosts));
    fresh();
    hw.filter = E1K_FILTER_MULTICAST;
    model_clear_trace();
    CHECK_EQ(e1k_set_mc_list(&hw, all_hosts, 1), E1K_OK);
    CHECK_EQ(M.reg[E1K_MTA / 4], 1u << 4);
    CHECK_EQ(model_trace_count(E1K_MTA + 4 * 32), 0);
    CHECK_EQ(model_trace_count(E1K_MTA + 4 * 31), 1);
}

/* ---- link change: K1 by speed, TIPG, preamble, EEE; the bounded flag wait ------------------- */

static void test_link_change(void)
{
    unsigned long long t0;

    /* 1000 full: K1 off, IPGT 8, receive configuration 1, no preamble
     * removal, LPI off */
    fresh();
    bring_up();
    MP_PHY(772, 20) = PCH2_I82579_LPI_CTRL_ENABLE_MASK;
    model_set_link(1, 1000, 1);
    model_clear_trace();
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0x08);
    CHECK_EQ(P.emi[PCH2_EMI_RX_CONFIG], 1);
    CHECK_EQ(MP_PHY(770, 16) & PCH2_HV_KMRN_FIFO_PREAMBLE_MASK, 0);
    CHECK_EQ(MP_PHY(772, 20) & PCH2_I82579_LPI_CTRL_ENABLE_MASK, 0);
    CHECK_EQ(hw.link_work_pending, 0);
    /* one flag for the whole job */
    CHECK_EQ(model_trace_count(E1K_EXTCNF_CTRL), 2);
    never_violated();

    /* a reset while up puts K1 back on; the next link check redoes the
     * work although it sees the link up as before */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK(hw.link_work_pending);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(hw.link_work_pending, 0);

    /* 100 full after a reset (K1 back on): K1 off */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    model_set_link(1, 100, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);

    /* 10 half: K1 stays, the K1 beacon 16 us, IPGT 0xFF, receive
     * configuration 0, one preamble removed */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_set_link(1, 10, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK_EQ(M.reg[E1K_FEXTNVM4 / 4] & 7, PCH2_FEXTNVM4_BEACON_DURATION_16USEC);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0xFF);
    CHECK_EQ(P.emi[PCH2_EMI_RX_CONFIG], 0);
    CHECK_EQ(MP_PHY(770, 16) & PCH2_HV_KMRN_FIFO_PREAMBLE_MASK, 1u << 12);

    /* autonegotiating against a partner forced to 100: the link by
     * parallel detection at 100 half, 0.26 with link but without
     * autonegotiation complete (0940 on a Q77 board). K1 goes by the
     * speed in STATUS: off (the references leave it on), with an I line */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    P.an_complete = 0;
    model_set_link(1, 100, 0);
    M.nlog = 0;
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0x08);
    CHECK_EQ(MP_PHY(770, 16) & PCH2_HV_KMRN_FIFO_PREAMBLE_MASK, 1u << 12);
    CHECK(model_log_has("without autonegotiation complete (parallel detection"));
    CHECK(model_log_has("(K1 off)"));
    /* the same at 1000 (0.26 not yet showing it when STATUS has the link) */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    /* and at 10 half by parallel detection: K1 stays, the beacon 16 us */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    M.reg[E1K_FEXTNVM4 / 4] &= ~7u;
    model_set_link(1, 10, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK_EQ(M.reg[E1K_FEXTNVM4 / 4] & 7, PCH2_FEXTNVM4_BEACON_DURATION_16USEC);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0xFF);
    P.an_complete = 1;
    never_violated();

    /* down: nothing touched */
    model_clear_trace();
    model_set_link(0, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_DOWN);
    CHECK_EQ(model_trace_count(E1K_MDIC), 0);
    never_violated();

    /* firmware holds the flag for 50 ms at link-up: the DPC waits at most
     * 2 + 10 ms, leaves the work pending, and the next link check does it */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(hw.link_work_pending, 0); /* the link was down */
    P.fw_flag_until_us = M.now_us + 50000;
    model_set_link(1, 1000, 1);
    model_clear_trace();
    t0 = M.now_us;
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK(M.now_us - t0 >= 10000);
    CHECK(M.now_us - t0 < 15000);
    CHECK(hw.link_work_pending);
    CHECK(model_log_has("deferred"));
    CHECK(model_log_has("firmware or hardware has it"));
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK_EQ(model_trace_count(E1K_MDIC), 0);
    /* 2 s later (CheckForHang): no change of state, the work done */
    os_msleep(2000);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(hw.link_work_pending, 0);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0x08);
    /* and not again */
    model_clear_trace();
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(model_trace_count(E1K_MDIC), 0);
    never_violated();

    /* a PHY error in the link-up work is logged, not retried */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    model_set_link(1, 100, 1);
    P.phy_accessible = 0;
    model_clear_trace();
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK(model_log_has("link-up work (K1, TIPG, EEE) failed"));
    CHECK_EQ(hw.link_work_pending, 0);
    P.phy_accessible = 1;
    never_violated();
}

/* ---- forced speed and duplex (docs/hw/pch2.md section 8.4) ---------------------------------- */

/* e1000_setup_copper_link_ich8lan with e1000_phy_force_speed_duplex_82577
 * for SpeedDuplex 1-4 with ForceLink: the order and values of FreeBSD's sequence, no
 * autonegotiation restart after it; then the link seen without
 * autonegotiation, with the MAC's forced speed and duplex, and the
 * link-up work by the forced speed (K1 off at 100) */
static void test_forced(void)
{
    static const struct {
        unsigned sd, speed;
        int full;
        u32 ctrl;
        u16 bmcr;
    } c[] = {
        { E1K_SD_10_HALF, 10, 0, E1K_CTRL_SPD_10, 0x0000 },
        { E1K_SD_10_FULL, 10, 1, E1K_CTRL_SPD_10 | E1K_CTRL_FD, 0x0100 },
        { E1K_SD_100_HALF, 100, 0, E1K_CTRL_SPD_100, 0x2000 },
        { E1K_SD_100_FULL, 100, 1, E1K_CTRL_SPD_100 | E1K_CTRL_FD, 0x2100 },
    };
    const u32 ctrl_mask = E1K_CTRL_SLU | E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | E1K_CTRL_ASDE |
                          E1K_CTRL_SPD_SEL | E1K_CTRL_FD | E1K_CTRL_RFCE | E1K_CTRL_TFCE;
    const u32 mdic_reg_an = E1K_MDIC_OP_WRITE | (0x1Fu << E1K_MDIC_REG_SHIFT);
    unsigned i;

    /* the INF's values are the enum's (install/W98E1KE.INF) */
    CHECK_EQ(E1K_SD_100_FULL, 4);
    CHECK(E1K_SD_FORCEABLE(E1K_SD_10_HALF) && E1K_SD_FORCEABLE(E1K_SD_100_FULL));
    CHECK(!E1K_SD_FORCEABLE(E1K_SD_AUTO) && !E1K_SD_FORCEABLE(E1K_SD_1000_FULL));

    for (i = 0; i < sizeof c / sizeof c[0]; i++) {
        int unforce, inband, eee_adv, ctrl_w, bmcr_w, mdix_w, k1_w;

        fresh();
        hw.speed_duplex = c[i].sd;
        hw.force_link = 1;
        CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
        CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
        P.an_complete = 1; /* the model shows it only with 0.0 AN_ENABLE */
        model_clear_trace();
        CHECK_EQ(e1k_hw_init(&hw), E1K_OK);

        /* 1. CTRL: SLU, FRCSPD and FRCDPX cleared, no pause */
        unforce = nth(E1K_CTRL, E1K_CTRL_SLU | E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX, E1K_CTRL_SLU, 0);
        /* 2. the Kumeran timeouts and in-band parameters */
        inband = model_trace_find(unforce, PCH2_KMRNCTRLSTA, PCH2_KMRNCTRLSTA_OFFSET | 0x3F,
                                  ((u32)PCH2_KMRN_INBAND_PARAM << PCH2_KMRNCTRLSTA_OFFSET_SHIFT) |
                                  0x3F);
        /* EEE off, then the MAC forced, then 0.0 */
        eee_adv = mdic_write_of(inband, 16, PCH2_EMI_EEE_ADVERTISEMENT);
        ctrl_w = nth(E1K_CTRL, E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX, E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX,
                     0);
        bmcr_w = mdic_write_of(ctrl_w, 0, c[i].bmcr);
        CHECK(unforce >= 0);
        CHECK(inband > unforce);
        CHECK(eee_adv > inband);
        CHECK(ctrl_w > eee_adv);
        CHECK(bmcr_w > ctrl_w);
        CHECK_EQ(P.kmrn[PCH2_KMRN_TIMEOUTS], 0xFFFF);
        CHECK_EQ(M.trace[ctrl_w].val & ctrl_mask,
                 E1K_CTRL_SLU | E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | c[i].ctrl);
        CHECK_EQ(M.reg[E1K_CTRL / 4] & ctrl_mask,
                 E1K_CTRL_SLU | E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX | c[i].ctrl);
        /* 0.0 as forced: autonegotiation off, no restart, no reset, and it
         * stays so: no write of 0.0 with AN_ENABLE, no OEM-bits restart,
         * no PHY reset after it */
        CHECK_EQ(MP_PHY(0, 0), c[i].bmcr);
        CHECK_EQ(model_trace_find(bmcr_w + 1, E1K_MDIC, mdic_reg_an | E1K_MII_CR_AN_ENABLE,
                                  E1K_MDIC_OP_WRITE | E1K_MII_CR_AN_ENABLE), -1);
        CHECK_EQ(model_trace_find(bmcr_w + 1, E1K_MDIC, mdic_reg_an | PCH2_HV_OEM_BITS_RESTART_AN,
                                  E1K_MDIC_OP_WRITE | (25u << E1K_MDIC_REG_SHIFT) |
                                  PCH2_HV_OEM_BITS_RESTART_AN), -1);
        CHECK_EQ(model_trace_find(bmcr_w + 1, E1K_CTRL, E1K_CTRL_PHY_RST, E1K_CTRL_PHY_RST), -1);
        CHECK(model_log_has("link forced"));
        /* MDI/MDI-X: manual MDI (0.18 bits 10:9 both clear; the PHY's
         * default is automatic), written before 0.0 */
        CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK, 0);
        mdix_w = mdic_write_of(inband, 18, MP_PHY(0, 18));
        CHECK(mdix_w > inband);
        CHECK(mdix_w < bmcr_w);
        CHECK(model_log_has("(MDI/MDI-X MDI)"));
        /* K1 by the forced speed before the MAC and 0.0 are forced: off
         * at 100 (page 770 selected between the EEE write and CTRL), the
         * beacon 16 us at 10 (K1 stays on, as at a 10 Mb/s link-up) */
        if (c[i].speed == 100) {
            k1_w = page_select(eee_adv, 770);
            CHECK(k1_w > eee_adv);
            CHECK(k1_w < ctrl_w);
            CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
            CHECK(model_log_has("770.17 0000 (K1 off)"));
        } else {
            k1_w = nth(E1K_FEXTNVM4, PCH2_FEXTNVM4_BEACON_DURATION_MASK,
                       PCH2_FEXTNVM4_BEACON_DURATION_16USEC, 0);
            CHECK(k1_w > eee_adv);
            CHECK(k1_w < ctrl_w);
            CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
            CHECK(model_log_has("(K1 on)"));
        }
        never_violated();

        /* the link: down until the partner's parallel detection settles,
         * then up without autonegotiation complete, with the MAC's forced
         * speed and duplex (the partner runs half duplex: a mismatch at
         * full duplex, invisible here as on the wire) */
        CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
        CHECK_EQ(hw.link.up, 0);
        model_set_link(1, c[i].speed, 0);
        M.nlog = 0;
        CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
        CHECK_EQ(hw.link.speed, c[i].speed);
        CHECK_EQ(hw.link.full_duplex, c[i].full);
        CHECK_EQ(MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE, 0);
        CHECK(model_log_has("link-up work, forced"));
        /* the link-up work by the forced speed: K1 off at 100 (the
         * references leave it on: 0.26 never shows autonegotiation
         * complete), the beacon at 10; TIPG and the preamble by duplex */
        if (c[i].speed == 100) {
            CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
        } else {
            CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
            CHECK_EQ(M.reg[E1K_FEXTNVM4 / 4] & 7, PCH2_FEXTNVM4_BEACON_DURATION_16USEC);
        }
        CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, c[i].speed == 10 && !c[i].full ? 0xFFu : 0x08u);
        CHECK_EQ(MP_PHY(770, 16) & PCH2_HV_KMRN_FIFO_PREAMBLE_MASK, c[i].full ? 0 : 1u << 12);
        CHECK_EQ(hw.link_work_pending, 0);
        never_violated();

        /* the diagnosis line: MAC and PHY as they are */
        M.nlog = 0;
        e1k_hw_link_diag(&hw, "test");
        CHECK(model_log_has("link diag (test)"));
        never_violated();
    }

    /* a reset while up at a forced speed: the PHY reset brings 0.0 back
     * to autonegotiation, init forces it again, the work is redone */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK_EQ(MP_PHY(0, 0), 0x2100);
    CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);

    /* back to autonegotiation: automatic MDI/MDI-X written again (the
     * register cleared here to see the write) */
    hw.speed_duplex = E1K_SD_AUTO;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    MP_PHY(0, 18) = PCH2_I82577_PHY_CTRL2_MANUAL_MDIX;
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK,
             PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX);
    CHECK(MP_PHY(0, 0) & E1K_MII_CR_AN_ENABLE);
    hw.speed_duplex = E1K_SD_100_FULL;

    /* the diagnosis with the flag busy: MAC only, no PHY access */
    P.fw_flag_until_us = M.now_us + 50000;
    M.nlog = 0;
    model_clear_trace();
    e1k_hw_link_diag(&hw, "busy");
    CHECK(model_log_has("PHY not read"));
    CHECK_EQ(model_trace_count(E1K_MDIC), 0);
    os_msleep(100);
    never_violated();
}

/* ---- halt and shutdown (docs/hw/pch2.md section 12) ---------------------------------------- */

static void test_stop(void)
{
    int imc, rctl, rst;

    fresh();
    bring_up();
    e1k_irq_enable(&hw);
    os_wr32(&hw, E1K_RCTL, E1K_RCTL_EN | E1K_RCTL_SECRC);
    os_wr32(&hw, E1K_TCTL, E1K_TCTL_EN | E1K_TCTL_PSP);
    os_wr32(&hw, PCH2_WUC, 1);
    model_clear_trace();
    P.phy_resets = 0;
    e1k_hw_stop(&hw);
    imc = model_trace_find(0, E1K_IMC, ~0u, ~0u);
    rctl = model_trace_find(0, E1K_RCTL, ~0u, 0);
    rst = model_trace_find(0, E1K_CTRL, E1K_CTRL_RST | E1K_CTRL_PHY_RST,
                           E1K_CTRL_RST | E1K_CTRL_PHY_RST);
    CHECK(imc >= 0);
    CHECK(imc < rctl);
    CHECK(rctl < rst);
    CHECK(M.trace[rst].t - M.trace[rctl].t >= 10000);
    CHECK_EQ(M.ims, 0);
    CHECK_EQ(P.phy_resets, 1);
    CHECK_EQ(M.reg[E1K_CTRL_EXT / 4] & E1K_CTRL_EXT_DRV_LOAD, 0);
    CHECK_EQ(model_last_write(PCH2_WUC), 0);
    CHECK_EQ(model_last_write(PCH2_WUFC), 0);
    CHECK_EQ(M.reg[E1K_RCTL / 4], 0);
    /* the PHY stays powered; PHY_CTRL and the OEM bits are left alone */
    CHECK_EQ(MP_PHY(0, 0) & PCH2_MII_CR_POWER_DOWN, 0);
    CHECK_EQ(model_trace_count(E1K_PHY_CTRL), 0);
    CHECK_EQ(M.reg[E1K_EXTCNF_CTRL / 4] & PCH2_EXTCNF_CTRL_GATE_PHY_CFG, 0);
    never_violated();
}

/* ---- the software LCD configuration from the NVM ------------------------------------------- */

static void test_sw_lcd_config(void)
{
    fresh();
    /* FEXTNVM.SW_CONFIG_ICH8M, two entries at dword 0x40 (word 0x80):
     * page 769 selected, then 769.25 = 0xBEEF */
    M.reg[E1K_FEXTNVM / 4] = PCH2_FEXTNVM_SW_CONFIG_ICH8M;
    M.reg[PCH2_EXTCNF_SIZE / 4] = 2u << 16;
    M.reg[E1K_EXTCNF_CTRL / 4] = 0x40u << 16;
    M.reg[PCH2_STRAP / 4] = 0x45u << 17;
    M.reg[E1K_PHY_CTRL / 4] = PCH2_PHY_CTRL_GBE_DISABLE;
    model_pch2_nvm_word(0, 0x80, 769u << 5);
    model_pch2_nvm_word(0, 0x81, 31);
    model_pch2_nvm_word(0, 0x82, 0xBEEF);
    model_pch2_nvm_word(0, 0x83, 25);
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(MP_PHY(769, 25), 0xBEEF);
    CHECK(!model_log_has("skipped"));
    CHECK_EQ(MP_PHY(768, 26) & 0x2FF, 0x45u | PCH2_HV_SMB_ADDR_VALID | PCH2_HV_SMB_ADDR_PEC_EN);
    CHECK(model_log_has("2 entries"));
    /* the OEM bits: gigabit disable copied, autonegotiation restarted */
    CHECK_EQ(MP_PHY(768, 25) & (PCH2_HV_OEM_BITS_GBE_DIS | PCH2_HV_OEM_BITS_LPLU |
                              PCH2_HV_OEM_BITS_RESTART_AN),
             PCH2_HV_OEM_BITS_GBE_DIS | PCH2_HV_OEM_BITS_RESTART_AN);
    never_violated();
}

/* an entry on the wake-up page 800 is skipped with a warning; the entries
 * after it are still written, and the reset succeeds */
static void test_sw_lcd_config_unsupported_page(void)
{
    fresh();
    M.reg[E1K_FEXTNVM / 4] = PCH2_FEXTNVM_SW_CONFIG_ICH8M;
    M.reg[PCH2_EXTCNF_SIZE / 4] = 4u << 16;
    M.reg[E1K_EXTCNF_CTRL / 4] = 0x40u << 16;
    model_pch2_nvm_word(0, 0x80, 800u << 5);
    model_pch2_nvm_word(0, 0x81, 31);
    model_pch2_nvm_word(0, 0x82, 0x1234);
    model_pch2_nvm_word(0, 0x83, 1);
    model_pch2_nvm_word(0, 0x84, 769u << 5);
    model_pch2_nvm_word(0, 0x85, 31);
    model_pch2_nvm_word(0, 0x86, 0xCAFE);
    model_pch2_nvm_word(0, 0x87, 26);
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("PHY 800.1 = 1234) on an unsupported page, skipped"));
    CHECK(!model_log_has("not supported by this driver"));
    CHECK_EQ(MP_PHY(769, 26), 0xCAFE);
    never_violated();
}

/* ---- a reset while the ME blocks the PHY reset, the link up at 10 half ------------------- */

static void test_reset_blocked_link_up(void)
{
    static struct e1k_tx_desc txd[E1K_TX_RING_SIZE];
    static struct e1k_txq txq;

    fresh();
    bring_up();
    memset(&txq, 0, sizeof txq);
    txq.desc = txd;
    model_set_link(1, 10, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0xFF);
    /* the ME blocks the PHY reset now: a MAC-only reset, then the rings as
     * MiniportReset sets them up; e1k_tx_init writes IPGT 8 */
    M.reg[E1K_FWSM / 4] = 0;
    P.phy_resets = 0;
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(P.phy_resets, 0);
    CHECK(hw.link_work_pending);
    e1k_tx_init(&hw, &txq);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0x08);
    /* the next link check sees no change and still redoes the work */
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0xFF);
    CHECK_EQ(hw.link_work_pending, 0);
    never_violated();
}

/* ---- the ME's register access: FWSM.PCIM2PCI and the tails ---------------------------------- */

static void test_arbiter(void)
{
    static struct e1k_txq txq;
    unsigned long long t0;
    int before;

    /* the ME off: no workaround, no FWSM poll */
    fresh();
    bring_up();
    CHECK_EQ(hw.wr_arbiter_wa, 0);
    P.pcim2pci_until_us = M.now_us + 1000;
    t0 = M.now_us;
    e1k_wr32(&hw, E1K_ITR, 1);
    CHECK_EQ(M.now_us, t0);
    P.pcim2pci_until_us = 0;
    P.writes_during_pcim2pci = 0;

    /* FWSM.FW_VALID at the probe: every write waits for PCIM2PCI */
    fresh();
    M.reg[E1K_FWSM / 4] |= PCH2_FWSM_FW_VALID;
    bring_up();
    CHECK_EQ(hw.wr_arbiter_wa, 1);
    CHECK(model_log_has("register writes wait for FWSM.PCIM2PCI"));
    P.pcim2pci_until_us = M.now_us + 1000;
    e1k_wr32(&hw, E1K_ITR, 2);
    CHECK(M.now_us >= P.pcim2pci_until_us);
    CHECK(M.now_us < P.pcim2pci_until_us + 100);
    CHECK_EQ(model_last_write(E1K_ITR), 2);
    CHECK_EQ(P.writes_during_pcim2pci, 0);
    /* a link-up's PHY work under the same condition */
    P.pcim2pci_until_us = M.now_us + 300;
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(P.writes_during_pcim2pci, 0);
    /* stuck: about 100 ms, then the write anyway, one warning */
    P.pcim2pci_until_us = M.now_us + 10000000ull;
    t0 = M.now_us;
    e1k_wr32(&hw, E1K_ITR, 3);
    e1k_wr32(&hw, E1K_ITR, 4);
    CHECK(M.now_us - t0 >= 2 * 99000ull);
    CHECK(M.now_us - t0 < 2 * 101000ull);
    CHECK_EQ(model_last_write(E1K_ITR), 4);
    CHECK_EQ(hw.arbiter_timeouts, 2);
    CHECK(model_log_has("FWSM.PCIM2PCI still set after 100 ms"));
    P.pcim2pci_until_us = 0;
    P.writes_during_pcim2pci = 0;

    /* a lost TDT write: read back, transmit stopped, a reset requested */
    memset(&txq, 0, sizeof txq);
    txq.ring.next_to_use = 5;
    os_wr32(&hw, E1K_TCTL, E1K_TCTL_EN | E1K_TCTL_PSP);
    os_wr32(&hw, E1K_TDT0, 0);
    P.drop_tail_reg = E1K_TDT0;
    e1k_tx_kick(&hw, &txq);
    CHECK_EQ(hw.tail_error, 1);
    CHECK_EQ(M.reg[E1K_TCTL / 4] & E1K_TCTL_EN, 0);
    CHECK(model_log_has("TDT 5 written, 0 read back"));
    /* a good write leaves it alone */
    before = model_trace_count(E1K_TCTL);
    txq.ring.next_to_use = 6;
    e1k_tx_kick(&hw, &txq);
    CHECK_EQ(M.reg[E1K_TDT0 / 4], 6);
    CHECK_EQ(model_trace_count(E1K_TCTL), before);
    /* the reset clears the request */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(hw.tail_error, 0);
    never_violated();
}

/* ---- halt, then MiniportInitialize again without a reboot (core/design.md section 10,
 * "Re-enable") ---------------------------------------------------------------------- */

/* the first driver instance: up at 1000 full with the link-up work done, then
 * MiniportHalt (e1k_hw_stop) */
static void first_instance_then_halt(void)
{
    fresh();
    bring_up();
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    e1k_hw_stop(&hw);
    /* what the halt leaves: MAC and PHY reset (K1 back on), the flag free,
     * not gated, DRV_LOAD clear, the PHY powered, the function in D0 */
    CHECK_EQ(P.sw_flag, 0);
    CHECK_EQ(hw.pch2.flag_held, 0);
    CHECK_EQ(M.reg[E1K_EXTCNF_CTRL / 4] & PCH2_EXTCNF_CTRL_GATE_PHY_CFG, 0);
    CHECK_EQ(M.reg[E1K_CTRL_EXT / 4] & E1K_CTRL_EXT_DRV_LOAD, 0);
    CHECK_EQ(MP_PHY(0, 0) & PCH2_MII_CR_POWER_DOWN, 0);
    CHECK(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE);
    CHECK_EQ(M.pm_state, 0);
    never_violated();
}

/* Windows between MiniportHalt and the next MiniportInitialize: new
 * resources (BAR0 f0000000, BAR1 f0020000, I/O 1000, as on a Q77 board)
 * written with the function in D3hot. The Q77 board had the function in
 * D0 (PMCSR 2000); its fault was another device at f0000000
 * (test_reenable_overlap); D3hot is the case e1k_pci_power_up covers */
static void windows_disable_enable(void)
{
    model_pci_write(E1K_PCI_COMMAND, 0, 2);
    model_pci_write(MODEL_PCI_PM + E1K_PCI_PM_PMCSR, 3, 2);
    model_pci_write(0x10, 0xF0000000u, 4);
    model_pci_write(0x14, 0xF0020000u, 4);
    model_pci_write(0x18, 0x00001001u, 4);
    model_pci_write(E1K_PCI_COMMAND, 7, 2);
}

/* the second instance: a new e1k_hw, as MiniportInitialize has it */
static void second_attach(void)
{
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x1502), E1K_OK);
    hw.bar1 = &fake_bar1;
    hw.speed_duplex = E1K_SD_AUTO;
}

/* what the second instance must reach: the flag holds, the PHY answers,
 * the link-up work is done at once */
static void second_instance_works(void)
{
    CHECK_EQ(hw.pch2.phy_id, PCH2_PHY_ID_82579);
    CHECK(!model_log_has("released unexpectedly"));
    CHECK(!model_log_has("waiting for the software flag"));
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link_work_pending, 0);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK(!model_log_has("deferred"));
    CHECK_EQ(hw.pch2.flag_timeouts, 0);
    CHECK_EQ(hw.pch2.flag_lost, 0);
    CHECK_EQ(M.pm_state, 0);
    /* Windows' resources survive the transition */
    CHECK_EQ(model_pci_read32(0x10), 0xF0000000u);
    CHECK_EQ(model_pci_read32(0x14), 0xF0020000u);
    CHECK_EQ(model_pci_read32(0x18), 0x00001001u);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    CHECK_EQ(model_pci_read32(E1K_PCI_INT_LINE) & 0xFF, 10);
    never_violated();
}

static void test_reenable_d3(void)
{
    int d0, first_mmio;
    unsigned i;

    first_instance_then_halt();
    windows_disable_enable();
    /* the model reproduces the Q77 board: from D3 the flag never sticks */
    CHECK_EQ(os_rd32(&hw, E1K_EXTCNF_CTRL), 0);
    CHECK_EQ(os_rd32(&hw, E1K_FEXTNVM), 0);

    second_attach();
    model_clear_trace();
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK(model_log_has("PMCSR 0003 (D3)"));
    CHECK(model_log_has("putting it into D0"));
    CHECK(model_log_has("restored: BAR0 f0000000, command 0007"));
    CHECK_EQ(M.d0_resets, 1);
    CHECK_EQ(P.function_resets, 1);
    /* D0 first, then 10 ms, then the header, the command register last */
    d0 = model_trace_find(0, MODEL_PCI_TRACE + MODEL_PCI_PM + E1K_PCI_PM_PMCSR, 3, 0);
    CHECK(d0 >= 0);
    CHECK(M.trace[d0 + 1].t - M.trace[d0].t >= 10000);
    CHECK_EQ(M.trace[M.ntrace - 1].reg, MODEL_PCI_TRACE + E1K_PCI_COMMAND);
    /* no register access before it */
    first_mmio = -1;
    for (i = 0; i < M.ntrace && first_mmio < 0; i++)
        if (M.trace[i].reg < MODEL_PCI_TRACE)
            first_mmio = (int)i;
    CHECK_EQ(first_mmio, -1);

    model_clear_trace();
    bring_up();
    CHECK_EQ(hw.pch2.pm_resets, 0); /* the probe needed no recovery */
    second_instance_works();

    /* in D0 already: logged, nothing written */
    model_clear_trace();
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK);
    CHECK(model_log_has("PMCSR 0000 (D0)"));
    CHECK_EQ(M.ntrace, 0);
}

/* a Q77 board's re-enable (core/design.md section 10, "Re-enable"): BAR0
 * moved onto f0000000, where a hidden device answers in the first page;
 * the check finds it before any register write, BAR1 is clean */
static void test_reenable_overlap(void)
{
    unsigned i, writes = 0;

    first_instance_then_halt();
    windows_disable_enable();
    second_attach();
    CHECK_EQ(e1k_pci_power_up(&hw), E1K_OK); /* MiniportInitialize's order */
    M.foreign_on = 1;
    M.foreign_page = 0;
    M.foreign_val = 0xE500BA01u;
    model_clear_trace();
    M.nlog = 0;
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_ERR_CONFLICT);
    CHECK(model_log_has("BAR0 f0000000 overlaps another device"));
    CHECK_EQ(e1k_pci_bar_check(&hw, 1, 0x1000), E1K_OK);
    CHECK(model_log_has("nothing else answers in BAR1 f0020000 (1 pages)"));
    for (i = 0; i < M.ntrace; i++)
        if (M.trace[i].reg < MODEL_PCI_TRACE)
            writes++;
    CHECK_EQ(writes, 0);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    M.foreign_on = 0;
    CHECK_EQ(e1k_pci_bar_check(&hw, 0, 0x20000), E1K_OK);
}

/* without the power-up (or a state it does not see): the probe finds the
 * flag broken with the ME off and recovers by a function reset, once */
static void test_reenable_probe_recovers(void)
{
    first_instance_then_halt();
    windows_disable_enable();
    second_attach();
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("does not hold with the ME off"));
    CHECK(model_log_has("function reset by D3hot -> D0"));
    CHECK(model_log_has("brought the controller back"));
    CHECK_EQ(hw.pch2.pm_resets, 1);
    CHECK_EQ(P.function_resets, 1);
    CHECK_EQ(M.d3_entries, 1); /* Windows'; ours finds it there already */
    CHECK_EQ(M.d0_resets, 1);
    CHECK(hw.pch2.probed);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    /* the counts of the probe before the recovery stay; nothing after it */
    hw.pch2.flag_timeouts = 0;
    hw.pch2.flag_lost = 0;
    M.nlog = 0;
    second_instance_works();
}

/* in D0, the flag dropped by the hardware while held (the log's
 * "software flag released unexpectedly"): recovered the same way */
static void test_flag_flaky_recovers(void)
{
    fresh();
    P.swflag_flaky = 1;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("released unexpectedly"));
    CHECK(model_log_has("brought the controller back"));
    CHECK_EQ(hw.pch2.pm_resets, 1);
    CHECK_EQ(P.function_resets, 1);
    CHECK_EQ(P.swflag_flaky, 0);
    CHECK_EQ(M.pm_state, 0);
    CHECK_EQ(model_pci_read32(0x10), 0xF7200000u);
    CHECK_EQ(model_pci_read32(E1K_PCI_COMMAND) & 0xFFFF, 7);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    hw.pch2.flag_lost = 0;
    hw.pch2.flag_timeouts = 0;
    M.nlog = 0;
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(hw.pch2.flag_lost, 0);
    never_violated();

    /* a fault the function reset does not clear: one try, logged, the
     * reset goes on as before (degraded, the link-up work deferred) */
    fresh();
    P.swflag_flaky = 1;
    P.broken_always = 1;
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("still does not hold after the function reset"));
    CHECK_EQ(hw.pch2.pm_resets, 1);
    CHECK_EQ(P.function_resets, 1);

    /* No_Soft_Reset: no function reset is tried */
    fresh();
    P.swflag_flaky = 1;
    M.no_soft_reset = 1;
    model_pci_write(MODEL_PCI_PM + E1K_PCI_PM_PMCSR, 0, 2);
    model_clear_trace();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK(model_log_has("No_Soft_Reset"));
    CHECK_EQ(hw.pch2.pm_resets, 0);
    CHECK_EQ(P.function_resets, 0);
    CHECK_EQ(M.d3_entries, 0);

    /* with the ME running a lost flag is not taken for a broken controller */
    fresh();
    P.swflag_flaky = 1;
    M.reg[E1K_FWSM / 4] |= PCH2_FWSM_FW_VALID;
    model_clear_trace();
    (void)e1k_hw_reset(&hw);
    CHECK_EQ(hw.pch2.pm_resets, 0);
    CHECK_EQ(M.d3_entries, 0);
}

/* the PHY found powered down (0.0 bit 11) is powered up by the link set-up */
static void test_power_up_phy(void)
{
    fresh();
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(e1k_hw_read_mac_addr(&hw), E1K_OK);
    MP_PHY(0, 0) |= PCH2_MII_CR_POWER_DOWN;
    model_clear_trace();
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK_EQ(MP_PHY(0, 0) & PCH2_MII_CR_POWER_DOWN, 0);
    CHECK(model_log_has("the PHY was powered down (0.0"));
    /* powered: no write for it */
    fresh();
    bring_up();
    CHECK(!model_log_has("powered down"));
    never_violated();
}

/* ---- parallel detection with the MAC at another speed; DebugMdix ---------------------------- */

static void test_parallel_detection_mac_speed(void)
{
    u32 ctrl;

    /* a Q77 board: 0.26 0940 (100, link, no autonegotiation complete), the
     * MAC's STATUS 10 half: the MAC forced to 100 half, the work by 100 */
    fresh();
    bring_up();
    P.an_complete = 0;
    P.mac_speed = 10;
    P.mac_full = 0;
    MP_PHY(770, 17) |= PCH2_HV_PM_CTRL_K1_ENABLE;
    model_set_link(1, 100, 0);
    M.nlog = 0;
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    ctrl = M.reg[E1K_CTRL / 4];
    CHECK(ctrl & E1K_CTRL_FRCSPD);
    CHECK(ctrl & E1K_CTRL_FRCDPX);
    CHECK_EQ(ctrl & E1K_CTRL_SPD_SEL, E1K_CTRL_SPD_100);
    CHECK_EQ(ctrl & (E1K_CTRL_FD | E1K_CTRL_ASDE), 0);
    CHECK(ctrl & E1K_CTRL_SLU);
    CHECK_EQ(hw.link.speed, 100);
    CHECK_EQ(hw.link.full_duplex, 0);
    CHECK(hw.pch2.mac_forced);
    CHECK(model_log_has("parallel detection: the MAC shows 10 Mbit/s half duplex, the PHY runs 100"));
    CHECK(model_log_has("link up, 100 Mbit/s, half duplex"));
    /* the work by the PHY's 100: K1 off, IPGT 8 (not 10 half's 0xFF),
     * receive configuration 1, one preamble removed (half duplex) */
    CHECK_EQ(MP_PHY(770, 17) & PCH2_HV_PM_CTRL_K1_ENABLE, 0);
    CHECK_EQ(M.reg[E1K_TIPG / 4] & 0x3FF, 0x08);
    CHECK_EQ(P.emi[PCH2_EMI_RX_CONFIG], 1);
    CHECK_EQ(MP_PHY(770, 16) & PCH2_HV_KMRN_FIFO_PREAMBLE_MASK, 1u << 12);
    /* STATUS now agrees: no change at the next check */
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    never_violated();

    /* link down: the MAC's speed free again; then autonegotiation at 1000 */
    model_set_link(0, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_DOWN);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX), 0);
    CHECK_EQ(hw.pch2.mac_forced, 0);
    CHECK(model_log_has("no longer forced"));
    P.mac_speed = 0;
    P.an_complete = 1;
    model_set_link(1, 1000, 1);
    M.nlog = 0;
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link.speed, 1000);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX), 0);
    CHECK(!model_log_has("parallel detection: the MAC"));
    never_violated();

    /* the MAC at 100 full against a parallel-detected 100: half duplex */
    fresh();
    bring_up();
    P.an_complete = 0;
    P.mac_speed = 100;
    P.mac_full = 1;
    model_set_link(1, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link.full_duplex, 0);
    CHECK(M.reg[E1K_CTRL / 4] & E1K_CTRL_FRCDPX);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & E1K_CTRL_FD, 0);
    /* a reset while forced: CTRL from the set-up, the flag cleared */
    CHECK_EQ(e1k_hw_reset(&hw), E1K_OK);
    CHECK_EQ(hw.pch2.mac_forced, 0);
    CHECK_EQ(e1k_hw_init(&hw), E1K_OK);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & (E1K_CTRL_FRCSPD | E1K_CTRL_FRCDPX), 0);

    /* MAC and PHY agree (100 half): nothing forced */
    fresh();
    bring_up();
    P.an_complete = 0;
    model_set_link(1, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & E1K_CTRL_FRCSPD, 0);
    CHECK_EQ(hw.pch2.mac_forced, 0);

    /* autonegotiation complete: the MAC is never touched, a mismatch or not */
    fresh();
    bring_up();
    P.mac_speed = 10;
    model_set_link(1, 100, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(M.reg[E1K_CTRL / 4] & E1K_CTRL_FRCSPD, 0);
    CHECK_EQ(hw.pch2.mac_forced, 0);

    /* a forced speed (ForceLink): the MAC is already forced, no change */
    fresh();
    hw.speed_duplex = E1K_SD_100_HALF;
    hw.force_link = 1;
    bring_up();
    ctrl = M.reg[E1K_CTRL / 4];
    P.an_complete = 0;
    model_set_link(1, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(M.reg[E1K_CTRL / 4], ctrl);
    CHECK_EQ(hw.pch2.mac_forced, 0);

    /* SpeedDuplex 3 without ForceLink autonegotiates: the MAC follows a
     * parallel-detected PHY as with 0 */
    fresh();
    hw.speed_duplex = E1K_SD_100_HALF;
    bring_up();
    CHECK_EQ(M.reg[E1K_CTRL / 4] & E1K_CTRL_FRCSPD, 0);
    P.an_complete = 0;
    P.mac_speed = 10;
    P.mac_full = 0;
    model_set_link(1, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link.speed, 100);
    CHECK(hw.pch2.mac_forced);
}

static void test_debug_mdix(void)
{
    static const unsigned sd[2] = { E1K_SD_AUTO, E1K_SD_100_HALF };
    unsigned i;

    for (i = 0; i < 2; i++) {
        fresh();
        hw.speed_duplex = sd[i];
        hw.force_link = 1;
        hw.mdix = E1K_MDIX_MDIX;
        bring_up();
        CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK,
                 PCH2_I82577_PHY_CTRL2_MANUAL_MDIX);
        fresh();
        hw.speed_duplex = sd[i];
        hw.force_link = 1;
        hw.mdix = E1K_MDIX_MDI;
        bring_up();
        CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK, 0);
        never_violated();
    }
    /* forced with MDI-X: the log names it */
    fresh();
    hw.speed_duplex = E1K_SD_100_FULL;
    hw.force_link = 1;
    hw.mdix = E1K_MDIX_MDIX;
    M.nlog = 0;
    bring_up();
    CHECK(model_log_has("(MDI/MDI-X MDI-X)"));
    /* the default: automatic when autonegotiating (SpeedDuplex 0 or a
     * restricted advertisement), MDI when forced */
    fresh();
    bring_up();
    CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK,
             PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX);
    fresh();
    hw.speed_duplex = E1K_SD_100_FULL;
    bring_up();
    CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK,
             PCH2_I82577_PHY_CTRL2_AUTO_MDI_MDIX);
    fresh();
    hw.speed_duplex = E1K_SD_100_FULL;
    hw.force_link = 1;
    bring_up();
    CHECK_EQ(MP_PHY(0, 18) & PCH2_I82577_PHY_CTRL2_MDIX_CFG_MASK, 0);
}

int main(void)
{
    test_attach();
    test_probe_and_reset();
    test_swflag();
    test_phy_power_on();
    test_reset_blocked();
    test_nvm();
    test_init();
    test_mta();
    test_link_change();
    test_forced();
    test_stop();
    test_sw_lcd_config();
    test_sw_lcd_config_unsupported_page();
    test_reset_blocked_link_up();
    test_arbiter();
    test_reenable_d3();
    test_reenable_overlap();
    test_reenable_probe_recovers();
    test_flag_flaky_recovers();
    test_power_up_phy();
    test_parallel_detection_mac_speed();
    test_debug_mdix();
    return check_done("test_pch2");
}
