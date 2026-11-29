/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_link.c - core/link.c (the link state machine), the interrupt
 * registers and core/stats.c against the register model (make test) */
#include <string.h>
#include "e1k.h"
#include "model.h"
#include "check.h"

static struct e1k_hw hw;
static const u8 mac[6] = { 0x52, 0x54, 0x00, 0xe1, 0x00, 0x01 };

static void test_decode(void)
{
    struct e1k_link l;

    e1k_link_decode(0, &l);
    CHECK_EQ(l.up, 0);
    CHECK_EQ(l.speed, 0);
    e1k_link_decode(E1K_STATUS_FD, &l); /* FD without LU: down */
    CHECK_EQ(l.up, 0);
    CHECK_EQ(l.full_duplex, 0);
    e1k_link_decode(0x00080283, &l); /* the VM's STATUS: up, 1000 full */
    CHECK_EQ(l.up, 1);
    CHECK_EQ(l.speed, 1000);
    CHECK_EQ(l.full_duplex, 1);
    e1k_link_decode(E1K_STATUS_LU | (1u << 6), &l);
    CHECK_EQ(l.speed, 100);
    CHECK_EQ(l.full_duplex, 0);
    e1k_link_decode(E1K_STATUS_LU | E1K_STATUS_FD, &l);
    CHECK_EQ(l.speed, 10);
    CHECK_EQ(l.full_duplex, 1);
    e1k_link_decode(E1K_STATUS_LU | (3u << 6), &l);
    CHECK_EQ(l.speed, 1000);
}

static void test_machine(void)
{
    model_power_on(mac);
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    CHECK_EQ(hw.link.up, 0);
    model_set_link(1, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link.up, 1);
    CHECK_EQ(hw.link.speed, 1000);
    CHECK_EQ(hw.link.full_duplex, 1);
    CHECK(model_log_has("link up, 1000 Mbit/s, full duplex"));
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    /* a new speed while up is a change too */
    model_set_link(1, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_UP);
    CHECK_EQ(hw.link.speed, 100);
    CHECK_EQ(hw.link.full_duplex, 0);
    model_set_link(0, 100, 0);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_WENT_DOWN);
    CHECK_EQ(hw.link.up, 0);
    CHECK_EQ(hw.link.speed, 0);
    CHECK(model_log_has("link down"));
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
    /* up, down, up between two looks: no change seen, as with a missed LSC */
    model_set_link(1, 1000, 1);
    model_set_link(0, 1000, 1);
    CHECK_EQ(e1k_link_update(&hw), E1K_LINK_NO_CHANGE);
}

static void test_irq(void)
{
    u32 icr;

    model_power_on(mac);
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    CHECK_EQ(e1k_irq_read(&hw), 0);
    /* masked: the cause is there, INT_ASSERTED is not */
    model_set_link(1, 1000, 1);
    icr = e1k_irq_read(&hw);
    CHECK_EQ(icr, E1K_ICR_LSC);
    CHECK_EQ(e1k_irq_read(&hw), 0); /* read clears */
    e1k_irq_enable(&hw);
    CHECK_EQ(M.ims, E1K_ICR_MASK_USED);
    CHECK_EQ(M.ims & (E1K_ICR_RXT0 | E1K_ICR_TXDW | E1K_ICR_LSC | E1K_ICR_RXO | E1K_ICR_RXDMT0 |
                      E1K_ICR_RXSEQ),
             E1K_ICR_MASK_USED);
    e1k_irq_raise(&hw, E1K_ICR_RXT0);
    icr = e1k_irq_read(&hw);
    CHECK_EQ(icr, E1K_ICR_RXT0 | E1K_ICR_INT_ASSERTED);
    e1k_irq_disable(&hw);
    CHECK_EQ(M.ims, 0);
    e1k_irq_raise(&hw, E1K_ICR_TXDW);
    CHECK_EQ(e1k_irq_read(&hw), E1K_ICR_TXDW);
}

static void test_stats(void)
{
    model_power_on(mac);
    memset(&hw, 0, sizeof hw);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    M.reg[E1K_GPRC / 4] = 10;
    M.reg[E1K_GPTC / 4] = 7;
    M.reg[E1K_CRCERRS / 4] = 2;
    M.reg[E1K_MPC / 4] = 1;
    M.reg[E1K_SCC / 4] = 3;
    M.reg[E1K_MCC / 4] = 4;
    M.reg[E1K_ALGNERRC / 4] = 5;
    e1k_stats_update(&hw);
    CHECK_EQ(hw.stats.gprc, 10);
    CHECK_EQ(hw.stats.gptc, 7);
    CHECK_EQ(hw.stats.crcerrs, 2);
    CHECK_EQ(hw.stats.mpc, 1);
    CHECK_EQ(hw.stats.scc, 3);
    CHECK_EQ(hw.stats.mcc, 4);
    CHECK_EQ(hw.stats.algnerrc, 5);
    CHECK_EQ(M.reg[E1K_GPRC / 4], 0); /* clear on read */
    M.reg[E1K_GPRC / 4] = 0xFFFFFFFFu;
    e1k_stats_update(&hw);
    M.reg[E1K_GPRC / 4] = 0xFFFFFFFFu;
    e1k_stats_update(&hw);
    CHECK_EQ(hw.stats.gprc, 10ull + 2ull * 0xFFFFFFFFull); /* past 32 bits */
    /* clearing the hardware's keeps the sums */
    M.reg[E1K_GPTC / 4] = 99;
    e1k_stats_clear_hw(&hw);
    CHECK_EQ(hw.stats.gptc, 7);
    CHECK_EQ(M.reg[E1K_GPTC / 4], 0);
}

int main(void)
{
    test_decode();
    test_machine();
    test_irq();
    test_stats();
    return check_done("test_link");
}
