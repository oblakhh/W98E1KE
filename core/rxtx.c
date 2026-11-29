/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * rxtx.c - the receive and transmit descriptor rings (docs/design.md "The data path",
 * core/design.md "Rings"): extended receive and legacy transmit
 * descriptors, one buffer of E1K_BUF_SIZE bytes per descriptor, buffers
 * owned by the caller and never moved.
 */
#include "e1k.h"
#include "os.h"

void e1k_rx_init(struct e1k_hw *hw, struct e1k_rxq *q)
{
    u32 i;

    q->ring.count = E1K_RX_RING_SIZE;
    q->ring.next_to_clean = 0;
    q->ring.next_to_use = 0;
    for (i = 0; i < E1K_RX_RING_SIZE; i++) {
        q->desc[i].addr_lo = q->buf_pa[i];
        q->desc[i].addr_hi = 0;
        q->desc[i].staterr = 0;
        q->desc[i].length_vlan = 0;
    }
    os_wmb();
    /* extended descriptors; QEMU fixes the format when RCTL is written
     * with EN, so RFCTL comes first (docs/hw/82574.md section 7) */
    e1k_wr32(hw, E1K_RFCTL, os_rd32(hw, E1K_RFCTL) | E1K_RFCTL_EXTEN);
    e1k_wr32(hw, E1K_RDBAL0, q->desc_pa);
    e1k_wr32(hw, E1K_RDBAH0, 0);
    e1k_wr32(hw, E1K_RDLEN0, E1K_RX_RING_SIZE * (u32)sizeof(struct e1k_rx_desc));
    e1k_wr32(hw, E1K_RDH0, 0);
    e1k_wr32(hw, E1K_RDT0, 0);
    /* no receive delay: the interrupt throttle alone moderates, and no
     * checksum offload (docs/design.md "Latency and interrupts") */
    e1k_wr32(hw, E1K_RDTR, 0);
    e1k_wr32(hw, E1K_RADV, 0);
    e1k_wr32(hw, E1K_RXCSUM, 0);
    e1k_wr32(hw, E1K_ITR, hw->itr);
    /* every descriptor but one to the hardware */
    e1k_wr32(hw, E1K_RDT0, e1k_rx_tail(q));
}

int e1k_rx_peek(struct e1k_rxq *q, u32 *len, u32 *staterr)
{
    u32 i = q->ring.next_to_clean;
    volatile struct e1k_rx_desc *d = &q->desc[i];
    u32 st = d->staterr;

    if (!(st & E1K_RXD_STAT_DD))
        return -1;
    os_rmb(); /* the rest of the write-back after DD */
    *staterr = st;
    *len = d->length_vlan & 0xFFFFu;
    return (int)i;
}

void e1k_rx_done(struct e1k_rxq *q, u32 idx)
{
    volatile struct e1k_rx_desc *d = &q->desc[idx];

    /* the write-back overwrote the address */
    d->addr_lo = q->buf_pa[idx];
    d->addr_hi = 0;
    d->staterr = 0;
    d->length_vlan = 0;
    q->ring.next_to_clean = e1k_ring_next(&q->ring, idx);
}

/* A ring's tail. With the arbiter workaround (core/design.md section 10, "Register
 * writes") the tail is read back, as Linux does for
 * the 82579 with the ME running: a wrong value means the write was lost, and the ring would run
 * on a wrong tail; its engine is stopped (the enable bit in ctl) and
 * tail_error asks the caller for a reset. */
static void write_tail(struct e1k_hw *hw, unsigned reg, unsigned ctl, u32 en, u32 val)
{
    u32 got;

    e1k_wr32(hw, reg, val);
    if (!hw->wr_arbiter_wa)
        return;
    got = os_rd32(hw, reg);
    if (got == val)
        return;
    e1k_wr32(hw, ctl, os_rd32(hw, ctl) & ~en);
    if (!hw->tail_error)
        os_log('E', "%s %u written, %u read back (the ME's register access): %s stopped, "
               "reset requested", reg == E1K_RDT0 ? "RDT" : "TDT", (unsigned)val,
               (unsigned)got, reg == E1K_RDT0 ? "receive" : "transmit");
    hw->tail_error = 1;
}

void e1k_rx_give_back(struct e1k_hw *hw, struct e1k_rxq *q)
{
    os_wmb(); /* the cleared descriptors before the tail */
    write_tail(hw, E1K_RDT0, E1K_RCTL, E1K_RCTL_EN, e1k_rx_tail(q));
}

void e1k_tx_init(struct e1k_hw *hw, struct e1k_txq *q)
{
    u32 i;

    q->ring.count = E1K_TX_RING_SIZE;
    q->ring.next_to_clean = 0;
    q->ring.next_to_use = 0;
    for (i = 0; i < E1K_TX_RING_SIZE; i++) {
        q->desc[i].addr_lo = q->buf_pa[i];
        q->desc[i].addr_hi = 0;
        q->desc[i].length = 0;
        q->desc[i].cso = 0;
        q->desc[i].cmd = 0;
        q->desc[i].status = 0;
        q->desc[i].css = 0;
        q->desc[i].special = 0;
    }
    os_wmb();
    e1k_wr32(hw, E1K_TDBAL0, q->desc_pa);
    e1k_wr32(hw, E1K_TDBAH0, 0);
    e1k_wr32(hw, E1K_TDLEN0, E1K_TX_RING_SIZE * (u32)sizeof(struct e1k_tx_desc));
    e1k_wr32(hw, E1K_TDH0, 0);
    e1k_wr32(hw, E1K_TDT0, 0);
    e1k_wr32(hw, E1K_TIDV, 0);
    e1k_wr32(hw, E1K_TADV, 0);
    e1k_wr32(hw, E1K_TIPG, E1K_TIPG_COPPER);
    /* enable, pad short packets, collision threshold 15, collision
     * distance 63 (e1000_config_collision_dist_generic), retransmit on late
     * collision */
    e1k_wr32(hw, E1K_TCTL, E1K_TCTL_EN | E1K_TCTL_PSP | (0x0Fu << E1K_TCTL_CT_SHIFT) |
                          (0x3Fu << E1K_TCTL_COLD_SHIFT) | E1K_TCTL_RTLC);
}

int e1k_tx_post(struct e1k_txq *q, u32 len)
{
    u32 i = q->ring.next_to_use;
    volatile struct e1k_tx_desc *d;

    if (e1k_ring_free(&q->ring) == 0 || len == 0 || len > E1K_BUF_SIZE)
        return -1;
    d = &q->desc[i];
    d->addr_lo = q->buf_pa[i];
    d->addr_hi = 0;
    d->length = (u16)len;
    d->cso = 0;
    d->css = 0;
    d->special = 0;
    d->status = 0;
    d->cmd = E1K_TXD_CMD_EOP | E1K_TXD_CMD_IFCS | E1K_TXD_CMD_RS;
    q->ring.next_to_use = e1k_ring_next(&q->ring, i);
    return (int)i;
}

void e1k_tx_kick(struct e1k_hw *hw, struct e1k_txq *q)
{
    os_wmb(); /* the descriptors and the frames before the tail */
    write_tail(hw, E1K_TDT0, E1K_TCTL, E1K_TCTL_EN, q->ring.next_to_use);
}

int e1k_tx_reclaim(struct e1k_txq *q, u8 *status)
{
    u32 i = q->ring.next_to_clean;
    u8 st;

    if (i == q->ring.next_to_use)
        return -1;
    st = q->desc[i].status;
    if (!(st & E1K_TXD_STAT_DD))
        return -1;
    os_rmb();
    if (status)
        *status = st;
    q->desc[i].status = 0;
    q->ring.next_to_clean = e1k_ring_next(&q->ring, i);
    return (int)i;
}
