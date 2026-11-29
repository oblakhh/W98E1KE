/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_ring.c - core/rxtx.c: ring arithmetic and wrap-around, receive
 * and transmit against the register model (make test) */
#include <string.h>
#include "e1k.h"
#include "model.h"
#include "check.h"

static struct e1k_rx_desc rxd[E1K_RX_RING_SIZE];
static struct e1k_tx_desc txd[E1K_TX_RING_SIZE];
static struct e1k_rxq rxq;
static struct e1k_txq txq;
static struct e1k_hw hw;

static const u8 mac[6] = { 0x52, 0x54, 0x00, 0xe1, 0x00, 0x01 };

/* what the hardware does with a received frame of len bytes */
static void hw_receive(u32 idx, u16 len, u32 errors)
{
    /* the extended write-back overwrites the whole descriptor */
    rxd[idx].addr_lo = 0x12345678u;
    rxd[idx].addr_hi = 0x9ABCDEF0u;
    rxd[idx].length_vlan = len;
    rxd[idx].staterr = E1K_RXD_STAT_DD | E1K_RXD_STAT_EOP | errors;
}

static void test_arith(void)
{
    struct e1k_ring r = { 256, 0, 0 };

    CHECK_EQ(e1k_ring_used(&r), 0);
    CHECK_EQ(e1k_ring_free(&r), 255);
    r.next_to_use = 255;
    CHECK_EQ(e1k_ring_used(&r), 255);
    CHECK_EQ(e1k_ring_free(&r), 0);
    r.next_to_clean = 250;
    r.next_to_use = 4; /* wrapped */
    CHECK_EQ(e1k_ring_used(&r), 10);
    CHECK_EQ(e1k_ring_free(&r), 245);
    CHECK_EQ(e1k_ring_next(&r, 255), 0);
    CHECK_EQ(e1k_ring_next(&r, 254), 255);
    r.next_to_clean = 0;
    r.next_to_use = 0;
    CHECK_EQ(e1k_ring_used(&r), 0);
}

static void test_rx(void)
{
    u32 i, len, expect = 0, total = 0, st;
    int idx, batch;

    for (i = 0; i < E1K_RX_RING_SIZE; i++)
        rxq.buf_pa[i] = 0x10000000u + i * E1K_BUF_SIZE;
    rxq.desc = rxd;
    rxq.desc_pa = 0x0FFF0000u;
    memset(rxd, 0xAA, sizeof rxd);
    hw.itr = 195;
    e1k_rx_init(&hw, &rxq);
    CHECK_EQ(model_last_write(E1K_RDBAL0), 0x0FFF0000u);
    CHECK_EQ(model_last_write(E1K_RDBAH0), 0);
    CHECK_EQ(model_last_write(E1K_RDLEN0), 4096);
    CHECK_EQ(model_last_write(E1K_RDH0), 0);
    CHECK_EQ(model_last_write(E1K_RDT0), 255); /* all but one to the hardware */
    CHECK_EQ(model_last_write(E1K_RDTR), 0);
    CHECK_EQ(model_last_write(E1K_RADV), 0);
    CHECK_EQ(model_last_write(E1K_ITR), 195);
    CHECK(model_trace_find(0, E1K_RDLEN0, ~0u, 4096) < model_trace_find(0, E1K_RDT0, ~0u, 255));
    CHECK_EQ(rxd[7].addr_lo, 0x10000000u + 7 * 2048);
    CHECK_EQ(rxd[7].addr_hi, 0);
    CHECK_EQ(rxd[7].staterr, 0);
    CHECK(model_last_write(E1K_RFCTL) & E1K_RFCTL_EXTEN);
    CHECK(model_trace_find(0, E1K_RFCTL, E1K_RFCTL_EXTEN, E1K_RFCTL_EXTEN) <
          model_trace_find(0, E1K_RDT0, ~0u, 255));
    CHECK_EQ(e1k_rx_peek(&rxq, &len, &st), -1);

    /* 5 rounds of the ring in batches of 1 to 200 frames */
    for (batch = 1; total < 5 * E1K_RX_RING_SIZE; batch = batch * 7 % 200 + 1) {
        u32 n = (u32)batch;
        if (n > E1K_RX_RING_SIZE - 1)
            n = E1K_RX_RING_SIZE - 1;
        for (i = 0; i < n; i++)
            hw_receive((expect + i) % E1K_RX_RING_SIZE, (u16)(60 + i), i == 2 ? E1K_RXD_ERR_CE : 0);
        for (i = 0; i < n; i++) {
            idx = e1k_rx_peek(&rxq, &len, &st);
            CHECK_EQ(idx, (expect + i) % E1K_RX_RING_SIZE);
            if (idx < 0)
                break;
            CHECK_EQ(len, 60 + i);
            CHECK(st & E1K_RXD_STAT_EOP);
            CHECK_EQ(st & E1K_RXD_ERR_FRAME, i == 2 ? E1K_RXD_ERR_CE : 0);
            e1k_rx_done(&rxq, (u32)idx);
            CHECK_EQ(rxd[idx].staterr, 0);
            CHECK_EQ(rxd[idx].addr_lo, rxq.buf_pa[idx]); /* the address written again */
            CHECK_EQ(rxd[idx].addr_hi, 0);
        }
        CHECK_EQ(e1k_rx_peek(&rxq, &len, &st), -1);
        e1k_rx_give_back(&hw, &rxq);
        expect = (expect + n) % E1K_RX_RING_SIZE;
        total += n;
        /* RDT is the last descriptor cleaned */
        CHECK_EQ(model_last_write(E1K_RDT0), (expect + E1K_RX_RING_SIZE - 1) % E1K_RX_RING_SIZE);
    }
}

static void test_tx(void)
{
    u32 i, posted = 0, done = 0, hw_done = 0;
    int idx, round;

    for (i = 0; i < E1K_TX_RING_SIZE; i++)
        txq.buf_pa[i] = 0x20000000u + i * E1K_BUF_SIZE;
    txq.desc = txd;
    txq.desc_pa = 0x0FFE0000u;
    e1k_tx_init(&hw, &txq);
    CHECK_EQ(model_last_write(E1K_TDBAL0), 0x0FFE0000u);
    CHECK_EQ(model_last_write(E1K_TDLEN0), 4096);
    CHECK_EQ(model_last_write(E1K_TDT0), 0);
    CHECK(model_last_write(E1K_TCTL) & E1K_TCTL_EN);
    CHECK(model_last_write(E1K_TCTL) & E1K_TCTL_PSP);
    CHECK_EQ(model_last_write(E1K_TIPG), 0x00602008u);
    CHECK(model_trace_find(0, E1K_TDLEN0, ~0u, 4096) < model_trace_find(0, E1K_TCTL, E1K_TCTL_EN, E1K_TCTL_EN));
    CHECK_EQ(e1k_tx_reclaim(&txq, NULL), -1);

    /* the ring fills at 255 */
    for (i = 0; i < 255; i++) {
        idx = e1k_tx_post(&txq, 100 + i);
        CHECK_EQ(idx, i);
    }
    CHECK_EQ(e1k_tx_post(&txq, 100), -1);
    CHECK_EQ(e1k_tx_pending(&txq), 255);
    CHECK_EQ(txd[3].cmd, E1K_TXD_CMD_EOP | E1K_TXD_CMD_IFCS | E1K_TXD_CMD_RS);
    CHECK_EQ(txd[3].length, 103);
    CHECK_EQ(txd[3].addr_lo, 0x20000000u + 3 * 2048);
    e1k_tx_kick(&hw, &txq);
    CHECK_EQ(model_last_write(E1K_TDT0), 255);
    /* nothing back before DD */
    CHECK_EQ(e1k_tx_reclaim(&txq, NULL), -1);
    for (i = 0; i < 255; i++)
        txd[i].status = E1K_TXD_STAT_DD;
    txd[0].status = E1K_TXD_STAT_DD | E1K_TXD_STAT_EC;
    {
        u8 st = 0;
        CHECK_EQ(e1k_tx_reclaim(&txq, &st), 0);
        CHECK_EQ(st, E1K_TXD_STAT_DD | E1K_TXD_STAT_EC);
        CHECK_EQ(txd[0].status, 0);
    }
    for (i = 1; i < 255; i++)
        CHECK_EQ(e1k_tx_reclaim(&txq, NULL), i);
    CHECK_EQ(e1k_tx_reclaim(&txq, NULL), -1);
    CHECK_EQ(e1k_tx_pending(&txq), 0);
    posted = done = hw_done = 255;

    /* 2000 frames more, the hardware completing in uneven steps */
    for (round = 0; posted < 2255; round++) {
        u32 n = (u32)(round * 37 % 90) + 1;
        for (i = 0; i < n && e1k_ring_free(&txq.ring); i++) {
            idx = e1k_tx_post(&txq, 60);
            CHECK_EQ(idx, posted % E1K_TX_RING_SIZE);
            posted++;
        }
        e1k_tx_kick(&hw, &txq);
        CHECK_EQ(model_last_write(E1K_TDT0), posted % E1K_TX_RING_SIZE);
        /* the hardware finishes some */
        n = (u32)(round * 53 % 70);
        while (n-- && hw_done < posted)
            txd[hw_done++ % E1K_TX_RING_SIZE].status = E1K_TXD_STAT_DD;
        while ((idx = e1k_tx_reclaim(&txq, NULL)) >= 0) {
            CHECK_EQ(idx, done % E1K_TX_RING_SIZE);
            done++;
        }
        CHECK_EQ(done, hw_done);
        CHECK_EQ(e1k_tx_pending(&txq), posted - done);
        CHECK_EQ(e1k_ring_free(&txq.ring), 255 - (posted - done));
    }
    CHECK_EQ(e1k_tx_post(&txq, 0), -1);
    CHECK_EQ(e1k_tx_post(&txq, E1K_BUF_SIZE + 1), -1);
}

static void test_itr(void)
{
    CHECK_EQ(e1k_itr_for_rate(20000), 195);
    CHECK_EQ(e1k_itr_for_rate(0), 0);
    CHECK_EQ(e1k_itr_for_moderation(E1K_MOD_OFF), 0);
    CHECK_EQ(e1k_itr_for_moderation(E1K_MOD_BALANCED), 195);
    CHECK_EQ(e1k_itr_for_moderation(E1K_MOD_LOW_LATENCY), 78);
    CHECK_EQ(e1k_itr_for_moderation(E1K_MOD_THROUGHPUT), 488);
    CHECK_EQ(E1K_MOD_DEFAULT, E1K_MOD_LOW_LATENCY);
    CHECK_EQ(e1k_itr_for_moderation(99), 78);
}

int main(void)
{
    model_power_on(mac);
    CHECK_EQ(e1k_hw_attach(&hw, 0x8086, 0x10D3), E1K_OK);
    test_arith();
    test_rx();
    test_tx();
    test_itr();
    return check_done("test_ring");
}
