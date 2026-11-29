/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * datapath.c - the interrupt, receive indication, MiniportTransferData
 * and MiniportSend (docs/design.md "The data path"; ndis/design.md "Interrupts",
 * "Receive indication", "Transmit").
 */
#include "adapter.h"
#include "bc.h"
#include "log.h"
#include "os.h"

/* ---- the ISR and what it shares ------------------------------------------- */

static __inline__ void atomic_or(volatile u32 *p, u32 v)
{
    __asm__ __volatile__("lock; orl %1, %0" : "+m"(*p) : "r"(v) : "memory");
}

static __inline__ u32 atomic_xchg(volatile u32 *p, u32 v)
{
    __asm__ __volatile__("xchgl %0, %1" : "+r"(v), "+m"(*p) : : "memory");
    return v;
}

/* HandleInterrupt is queued: dpc_pending, and since when (the lost-DPC
 * timer's measure, init.c). A claim (new) needs the controller unmasked,
 * so it starts a new wait even if dpc_pending was left set (a reset in
 * between); a heal starts one only if none is pending. */
static __inline__ void set_dpc_pending(adapter_t *a, int new)
{
    if (new || !a->dpc_pending) {
        unsigned long long t = e1k_rdtsc();
        a->lost_seen = 0;
        a->dpc_pending_tsc_lo = (u32)t;
        a->dpc_pending_tsc_hi = (u32)(t >> 32);
        BC->dpc_pending_tsc_lo = (cr_u32)t;
        BC->dpc_pending_tsc_hi = (cr_u32)(t >> 32);
    }
    a->dpc_pending = 1;
}

/* Called while the driver holds the controller masked (irq_enabled 0):
 * the interrupt cannot be ours and ICR is not read. Except in one state
 * that must never occur: IMS set while irq_enabled is 0. On a
 * level-triggered line nobody would claim that interrupt and it would
 * fire without end. So after 64 such calls in a row (and every 256 after)
 * IMS is read once: set (outside a reset or a stop), the ISR masks the
 * controller and claims the interrupt; CheckForHang logs it. */
static void isr_masked(adapter_t *a, PBOOLEAN recognized, PBOOLEAN queue_dpc)
{
    cr_u32 run = ++BC->masked_run;
    u32 ims, icr;

    BC->isr_masked++;
    if (run > BC->masked_run_max)
        BC->masked_run_max = run;
    bc_isr_place(CR_S_MASKED);
    if ((run & 255u) != 64u) {
        if ((run & 4095u) == 0)
            crumbs_flush_hot();
        return;
    }
    if (!a->hw_running || a->hw_busy || a->stopped)
        return;
    BC->storm_checks++;
    ims = os_rd32(&a->hw, E1K_IMS);
    BC->storm_ims = ims;
    if (ims && ims != 0xFFFFFFFFu) {
        e1k_irq_disable(&a->hw);
        (void)os_rd32(&a->hw, E1K_STATUS);
        icr = e1k_irq_read(&a->hw);
        BC->storm_status = icr;
        atomic_or(&a->icr_pending, icr);
        set_dpc_pending(a, 0);
        BC->storm_heals++;
        bc_isr_place(CR_S_HEAL);
        *recognized = TRUE;
        *queue_dpc = TRUE;
    }
    crumbs_flush_hot();
}

/* The ISR (direction 8). While the driver holds the controller masked
 * (irq_enabled 0) the interrupt cannot be ours and ICR is not read: a call
 * for another device on a shared line would otherwise consume our latched
 * causes. Unmasked, the interrupt is ours when ICR has a cause we enabled
 * (INT_ASSERTED alone proves nothing in QEMU, docs/hw/82574.md section 7);
 * then the controller is masked with IMC, the write flushed by a read
 * (FreeBSD's E1000_WRITE_FLUSH after IMC): the controller's INTx is
 * deasserted before NDIS ends the interrupt, and the line does not fire
 * once more for nobody. The causes are kept for HandleInterrupt. */
VOID NTAPI e1k_isr(PBOOLEAN recognized, PBOOLEAN queue_dpc, NDIS_HANDLE ctx)
{
    adapter_t *a = ctx;
    u32 en = a->irq_enabled, icr;
    cr_u32 mmio = BC->mmio_last, n;

    *recognized = FALSE;
    *queue_dpc = FALSE;
    BC->isr_calls++;
    bc_if_seen(CR_C_ISR);
    bc_isr_esp();
    bc_isr_place(CR_S_ENTER);
    if ((BC->isr_calls & 1023u) == 1)
        BC->imr_isr = bc_imr();
    if (!en) {
        a->isr_foreign++;
        isr_masked(a, recognized, queue_dpc);
        goto out;
    }
    icr = e1k_irq_read(&a->hw);
    if (icr == 0xFFFFFFFFu || !(icr & en)) {
        a->isr_foreign++;
        if (icr == 0xFFFFFFFFu)
            BC->isr_ones++;
        else
            BC->isr_foreign++;
        bc_isr_place(CR_S_FOREIGN);
        goto out;
    }
    e1k_irq_disable(&a->hw);
    (void)os_rd32(&a->hw, E1K_STATUS);
    a->irq_enabled = 0;
    BC->irq_enabled = 0;
    atomic_or(&a->icr_pending, icr);
    set_dpc_pending(a, 1);
    a->isr_claimed++;
    BC->isr_claimed++;
    BC->masked_run = 0;
    n = BC->icr_n++ % CR_ICR_HIST;
    bc_tsc(&BC->icr[n].tsc_lo, &BC->icr[n].tsc_hi);
    BC->icr[n].icr = icr;
    BC->icr[n].isr_call = BC->isr_calls;
    BC->last_icr = icr;
    BC->last_icr_tsc_lo = BC->icr[n].tsc_lo;
    BC->last_icr_tsc_hi = BC->icr[n].tsc_hi;
    bc_isr_place(CR_S_CLAIM);
    *recognized = TRUE;
    *queue_dpc = TRUE;
    /* DebugLoseDpc: claimed and masked, but no HandleInterrupt asked of
     * NDIS, as if NDIS had lost it (the lost-DPC timer's test) */
    if (a->debug_lose_dpc && ++a->lose_count >= a->debug_lose_dpc) {
        a->lose_count = 0;
        *queue_dpc = FALSE;
    }
    if ((BC->isr_claimed & 15u) == 0)
        crumbs_flush_hot();
out:
    BC->mmio_last_isr = BC->mmio_last;
    BC->mmio_last = mmio;
}

/* The flag and the mask change together, with interrupts off on the CPU
 * as well: whatever NdisMSynchronizeWithInterrupt does on Windows 98 (its
 * interrupt flag is recorded in the breadcrumbs, if_seen), an ISR call
 * between the two stores would otherwise see irq_enabled set and IMS
 * clear, claim, mask, and leave IMS set behind it with irq_enabled 0. */
static BOOLEAN NTAPI sync_irq_on(PVOID ctx)
{
    adapter_t *a = ctx;
    unsigned fl;

    bc_if_seen(CR_C_SYNC);
    if ((BC->irq_on & 1023u) == 1)
        BC->imr_sync = bc_imr();
    fl = bc_irq_save();
    a->irq_enabled = a->hw.ims;
    BC->irq_enabled = a->hw.ims;
    e1k_irq_enable(&a->hw);
    bc_irq_restore(fl);
    return TRUE;
}

static BOOLEAN NTAPI sync_irq_off(PVOID ctx)
{
    adapter_t *a = ctx;
    unsigned fl;

    bc_if_seen(CR_C_SYNC);
    fl = bc_irq_save();
    a->irq_enabled = 0;
    BC->irq_enabled = 0;
    e1k_irq_disable(&a->hw);
    (void)os_rd32(&a->hw, E1K_STATUS);
    bc_irq_restore(fl);
    return TRUE;
}

/* unmask and mask in step with the ISR: the flag and IMS change together */
void e1k_irq_on(adapter_t *a)
{
    if (a->stopped)
        return;
    BC->irq_on++;
    if (a->irq_registered)
        NdisMSynchronizeWithInterrupt(&a->interrupt, sync_irq_on, a);
    else
        sync_irq_on(a);
}

void e1k_irq_off(adapter_t *a)
{
    BC->irq_off++;
    if (a->irq_registered)
        NdisMSynchronizeWithInterrupt(&a->interrupt, sync_irq_off, a);
    else
        sync_irq_off(a);
}

/* ---- link ------------------------------------------------------------------ */

void e1k_indicate_link(adapter_t *a, unsigned ctx)
{
    int up = a->hw.link.up;

    if (up)
        a->last_speed = a->hw.link.speed;
    if (up == a->media_connected)
        return;
    a->media_connected = up;
    BC->status_ind++;
    BC->media = (cr_u32)up;
    bc_event(ctx, CR_S_STATUS);
    NdisMIndicateStatus(a->handle, up ? NDIS_STATUS_MEDIA_CONNECT : NDIS_STATUS_MEDIA_DISCONNECT,
                        NULL, 0);
    NdisMIndicateStatusComplete(a->handle);
    bc_event(ctx, CR_S_STATUS_DONE);
    LOGI("indicated %s", up ? "NDIS_STATUS_MEDIA_CONNECT" : "NDIS_STATUS_MEDIA_DISCONNECT");
}

/* ---- transmit -------------------------------------------------------------- */

void e1k_tx_complete(adapter_t *a, unsigned ctx)
{
    int idx;
    u8 st = 0;
    unsigned n = 0;

    while ((idx = e1k_tx_reclaim(&a->txq, &st)) >= 0) {
        PNDIS_PACKET p = a->tx_packet[idx];
        int bad = (st & (E1K_TXD_STAT_EC | E1K_TXD_STAT_LC)) != 0;
        a->tx_packet[idx] = NULL;
        a->tx_done++;
        if (bad)
            a->tx_err++;
        else
            a->tx_ok++;
        if (p) {
            BC->send_completes++;
            bc_place(ctx, CR_S_TXC);
            NdisMSendComplete(a->handle, p, bad ? NDIS_STATUS_FAILURE : NDIS_STATUS_SUCCESS);
            bc_place(ctx, CR_S_TXC_DONE);
        }
        n++;
    }
    if (n && a->tx_resources_needed) {
        a->tx_resources_needed = 0;
        BC->res_avail++;
        bc_event(ctx, CR_S_RESAVAIL);
        NdisMSendResourcesAvailable(a->handle);
        bc_event(ctx, CR_S_RESAVAIL_DONE);
    }
}

/* MiniportReset: the pending packets are dropped, never completed: NDIS
 * completes them itself, and a late NdisMSendComplete for one of them
 * faults inside NDIS (docs/windows98-ndis.md "Reset") */
void e1k_tx_forget(adapter_t *a)
{
    unsigned i, n = 0;

    for (i = 0; i < E1K_TX_RING_SIZE; i++) {
        if (a->tx_packet[i])
            n++;
        a->tx_packet[i] = NULL;
    }
    a->tx_resources_needed = 0;
    if (n)
        LOGW("reset: %u pended sends left to NDIS", n);
}

/* Serialized and NDIS 3 style: one packet, copied into the buffer of the
 * next descriptor, NDIS_STATUS_PENDING until its descriptor is written back
 * (docs/design.md "The data path"). A full ring returns NDIS_STATUS_RESOURCES; NDIS
 * queues the packet until NdisMSendResourcesAvailable. */
static NDIS_STATUS send(adapter_t *a, PNDIS_PACKET packet)
{
    PNDIS_BUFFER buf = NULL;
    PVOID va = NULL;
    UINT blen = 0, total = 0, copied = 0, nbuf = 0;
    u32 idx = a->txq.ring.next_to_use;
    unsigned char *dst = a->tx_buf[idx];

    if (a->stopped) {
        a->tx_err++;
        return NDIS_STATUS_FAILURE;
    }
    if (e1k_ring_free(&a->txq.ring) == 0) {
        a->tx_resources_needed = 1;
        BC->send_resources++;
        return NDIS_STATUS_RESOURCES;
    }
    NdisGetFirstBufferFromPacket(packet, &buf, &va, &blen, &total);
    if (total < E1K_ETH_HLEN || total > E1K_MAX_FRAME) {
        a->tx_err++;
        LOGW("send of %u bytes refused", (unsigned)total);
        return NDIS_STATUS_FAILURE;
    }
    while (buf && nbuf < 64) {
        NdisQueryBuffer(buf, &va, &blen);
        if (copied + blen > total)
            break;
        NdisMoveMemory(dst + copied, va, blen);
        copied += blen;
        nbuf++;
        NdisGetNextBuffer(buf, &buf);
    }
    if (copied != total || buf) {
        a->tx_err++;
        LOGE("send: the packet's %u buffers hold %u+ bytes, NDIS says %u", (unsigned)nbuf,
             (unsigned)copied, (unsigned)total);
        return NDIS_STATUS_FAILURE;
    }
    if (nbuf > 1 && a->multi_buffer_seen++ == 0)
        LOGI("first send of %u buffers (%u bytes) walked through NDIS_BUFFER.Next",
             (unsigned)nbuf, (unsigned)total);
    a->tx_packet[idx] = packet;
    (void)e1k_tx_post(&a->txq, total);
    if (a->log_packets)
        LOGD("tx %u: %u bytes in %u buffers, to %02x:%02x:%02x:%02x:%02x:%02x type %02x%02x",
             (unsigned)idx, (unsigned)total, (unsigned)nbuf, dst[0], dst[1], dst[2], dst[3],
             dst[4], dst[5], dst[12], dst[13]);
    /* QEMU transmits inside this write (docs/hw/82574.md section 7): the
     * packet is recorded before it. DebugHoldTx leaves the send pending. */
    if (!a->tx_held) {
        bc_place(CR_C_SEND, CR_S_KICK);
        e1k_tx_kick(&a->hw, &a->txq);
        BC->tdt_written = a->txq.ring.next_to_use;
    }
    return NDIS_STATUS_PENDING;
}

NDIS_STATUS NTAPI e1k_send(NDIS_HANDLE ctx, PNDIS_PACKET packet, UINT flags)
{
    adapter_t *a = ctx;
    cr_u32 outer = bc_enter(CR_C_SEND);
    NDIS_STATUS st;

    (void)flags;
    BC->sends++;
    bc_tsc(&BC->send_tsc_lo, &BC->send_tsc_hi);
    st = send(a, packet);
    if (st != NDIS_STATUS_PENDING && st != NDIS_STATUS_RESOURCES)
        BC->send_fail++;
    bc_leave(CR_C_SEND, outer);
    if ((BC->sends & 63u) == 0)
        crumbs_flush_hot();
    return st;
}

/* ---- receive ---------------------------------------------------------------- */

/* Are NDIS_MINIPORT_BLOCK's Ethernet receive handlers the filter functions
 * the driver calls in their place (direction 11, ndis/design.md "Receive
 * indication")? Checked once per receive batch; logged when the answer
 * changes (the first time: either way). */
static int eth_ready(adapter_t *a)
{
    PVOID ind, cmp, db;
    int ok;

    db = e1k_mb_field(a->handle, E1K_MB_ETH_DB);
    ind = e1k_mb_field(a->handle, E1K_MB_ETH_RX_INDICATE);
    cmp = e1k_mb_field(a->handle, E1K_MB_ETH_RX_COMPLETE);
    ok = db && ind == (PVOID)EthFilterDprIndicateReceive &&
         cmp == (PVOID)EthFilterDprIndicateReceiveComplete ? 1 : -1;
    if (ok == a->eth_check)
        return ok > 0;
    a->eth_check = ok;
    if (ok > 0)
        LOGI("receive indication: block +%03x EthDB %p, +%03x and +%03x are "
             "EthFilterDprIndicateReceive %p and ...Complete %p", E1K_MB_ETH_DB, db,
             E1K_MB_ETH_RX_INDICATE, E1K_MB_ETH_RX_COMPLETE, ind, cmp);
    else
        LOGE("receive indication refused: block +%03x %p +%03x %p +%03x %p, expected "
             "EthFilterDprIndicateReceive %p and ...Complete %p; frames are dropped",
             E1K_MB_ETH_DB, db, E1K_MB_ETH_RX_INDICATE, ind, E1K_MB_ETH_RX_COMPLETE, cmp,
             (PVOID)EthFilterDprIndicateReceive, (PVOID)EthFilterDprIndicateReceiveComplete);
    return ok > 0;
}

static void rx_process(adapter_t *a, unsigned ctx)
{
    u32 len = 0, st = 0;
    int idx;
    unsigned n = 0, indicated = 0;
    int ready = 0;               /* 0 not checked in this batch, 1 yes, -1 no */
    PVOID db = NULL;

    bc_place(ctx, CR_S_RX);
    while (n < E1K_RX_RING_SIZE && (idx = e1k_rx_peek(&a->rxq, &len, &st)) >= 0) {
        unsigned char *f = a->rx_buf[idx];
        n++;
        BC->rx_desc++;
        if (!(st & E1K_RXD_STAT_EOP) || (st & E1K_RXD_ERR_FRAME) || len < E1K_ETH_HLEN ||
            len > E1K_MAX_FRAME) {
            a->rx_err++;
            BC->rx_bad++;
            if (a->log_packets)
                LOGD("rx %d: dropped, %u bytes, staterr %08x", idx, (unsigned)len, (unsigned)st);
        } else if (!a->packet_filter) {
            a->rx_dropped++;
        } else if ((ready ? ready : (ready = eth_ready(a) ? 1 : -1)) < 0 ||
                   !(db = e1k_mb_field(a->handle, E1K_MB_ETH_DB))) {
            a->rx_err++;
        } else {
            if (a->log_packets)
                LOGD("rx %d: %u bytes from %02x:%02x:%02x:%02x:%02x:%02x type %02x%02x", idx,
                     (unsigned)len, f[6], f[7], f[8], f[9], f[10], f[11], f[12], f[13]);
            /* the whole frame as look-ahead; MiniportTransferData copies
             * from it while the indication runs */
            a->rx_cur.data = f;
            a->rx_cur.len = len;
            bc_place(ctx, CR_S_IND);
            EthFilterDprIndicateReceive(db, (NDIS_HANDLE)&a->rx_cur, (PCHAR)f, f, E1K_ETH_HLEN,
                                        f + E1K_ETH_HLEN, len - E1K_ETH_HLEN,
                                        len - E1K_ETH_HLEN);
            bc_place(ctx, CR_S_IND_DONE);
            a->rx_cur.data = NULL;
            a->rx_ok++;
            BC->rx_indicated++;
            indicated++;
            if ((BC->rx_indicated & 63u) == 0)
                crumbs_flush_where();
        }
        e1k_rx_done(&a->rxq, (u32)idx);
        if ((n & 63) == 0)
            e1k_rx_give_back(&a->hw, &a->rxq);
    }
    if (n)
        e1k_rx_give_back(&a->hw, &a->rxq);
    if (indicated) {
        BC->rx_complete++;
        bc_tsc(&BC->rx_tsc_lo, &BC->rx_tsc_hi);
        bc_place(ctx, CR_S_INDC);
        EthFilterDprIndicateReceiveComplete(db);
        bc_place(ctx, CR_S_INDC_DONE);
    }
    bc_place(ctx, CR_S_RX_DONE);
}

static NDIS_STATUS transfer_data(PNDIS_PACKET packet, PUINT transferred, NDIS_HANDLE rx_ctx,
                                 UINT offset, UINT len)
{
    const struct rx_frame *f = rx_ctx;
    PNDIS_BUFFER buf = NULL;
    PVOID va = NULL;
    UINT blen = 0, total = 0, done = 0, n, avail, guard = 0;
    const unsigned char *src;

    *transferred = 0;
    if (!f || !f->data) {
        LOGE("MiniportTransferData outside a receive indication");
        return NDIS_STATUS_FAILURE;
    }
    avail = f->len - E1K_ETH_HLEN;
    if (offset >= avail)
        return NDIS_STATUS_SUCCESS;
    if (len > avail - offset)
        len = avail - offset;
    src = f->data + E1K_ETH_HLEN + offset;
    NdisGetFirstBufferFromPacket(packet, &buf, &va, &blen, &total);
    while (buf && done < len && guard++ < 64) {
        NdisQueryBuffer(buf, &va, &blen);
        n = blen < len - done ? blen : len - done;
        NdisMoveMemory(va, src + done, n);
        done += n;
        NdisGetNextBuffer(buf, &buf);
    }
    *transferred = done;
    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS NTAPI e1k_transfer_data(PNDIS_PACKET packet, PUINT transferred, NDIS_HANDLE ctx,
                                    NDIS_HANDLE rx_ctx, UINT offset, UINT len)
{
    cr_u32 outer = bc_enter(CR_C_TD);
    NDIS_STATUS st;

    (void)ctx;
    BC->td_calls++;
    st = transfer_data(packet, transferred, rx_ctx, offset, len);
    BC->td_bytes += *transferred;
    bc_leave(CR_C_TD, outer);
    return st;
}

/* ---- HandleInterrupt -------------------------------------------------------- */

/* the software and (every 32nd run, and at every CheckForHang) the
 * hardware ring positions, for the breadcrumbs */
void e1k_bc_snapshot(adapter_t *a, int regs)
{
    BC->rx_ntc = a->rxq.ring.next_to_clean;
    BC->rdt_written = e1k_rx_tail(&a->rxq);
    BC->tx_ntc = a->txq.ring.next_to_clean;
    BC->tx_ntu = a->txq.ring.next_to_use;
    BC->tx_pending = e1k_tx_pending(&a->txq);
    BC->tx_res_needed = (cr_u32)a->tx_resources_needed;
    BC->stopped = (cr_u32)a->stopped;
    BC->link_up = (cr_u32)a->hw.link.up;
    BC->media = (cr_u32)a->media_connected;
    if (regs && a->hw_running && !a->stopped) {
        BC->snap_dpc = BC->dpc_runs;
        BC->hw_rdh = os_rd32(&a->hw, E1K_RDH0);
        BC->hw_rdt = os_rd32(&a->hw, E1K_RDT0);
        BC->hw_tdh = os_rd32(&a->hw, E1K_TDH0);
        BC->hw_tdt = os_rd32(&a->hw, E1K_TDT0);
    }
}

/* Both rings are walked by DD every time, whatever the causes say: a
 * cause can be lost to a read of ICR the driver did not make for itself
 * (docs/hw/82574.md section 7). ctx is CR_C_DPC, or CR_C_TIMER or CR_C_CHK
 * when the lost-DPC timer or CheckForHang runs a HandleInterrupt that NDIS
 * did not (init.c). */
void e1k_dpc_body(adapter_t *a, unsigned ctx)
{
    u32 icr = atomic_xchg(&a->icr_pending, 0);

    a->dpc_pending = 0;
    a->lost_seen = 0;
    BC->masked_run = 0;
    /* queued before the shutdown handler or a failed reset stopped the
     * controller: nothing to do, and interrupts stay off */
    if (a->stopped) {
        BC->dpc_stopped++;
        return;
    }
    if (icr & (E1K_ICR_LSC | E1K_ICR_RXSEQ)) {
        BC->link_updates++;
        bc_event(ctx, CR_S_LINK);
        if (e1k_link_update(&a->hw) != E1K_LINK_NO_CHANGE) {
            BC->link_changes++;
            e1k_indicate_link(a, ctx);
        }
        bc_event(ctx, CR_S_LINK_DONE);
    }
    e1k_tx_complete(a, ctx);
    rx_process(a, ctx);
    if (icr & E1K_ICR_RXO) {
        /* out of descriptors: RDT once more, even with none done, in case
         * a tail write was lost (ndis/design.md section 9) */
        a->rx_dropped++;
        BC->rxo++;
        bc_place(ctx, CR_S_RXO);
        e1k_rx_give_back(&a->hw, &a->rxq);
    }
    e1k_bc_snapshot(a, (BC->dpc_runs & 31u) == 0);
    bc_place(ctx, CR_S_IRQ_ON);
    e1k_irq_on(a);
    bc_place(ctx, CR_S_IRQ_ON_DONE);
}

/* NDIS's tag of who holds the miniport lock (block +394h, docs/windows98-ndis.md):
 * whether this run came straight from the DPC or was deferred because the
 * lock was busy */
static void dpc_tag(adapter_t *a)
{
    u32 tag = e1k_nb_rd32(a, E1K_NB_LOCK_TAG);

    if (tag == E1K_NB_TAG_DPC)
        BC->dpc_tag_direct++;
    else if (tag == E1K_NB_TAG_DPC_TIMER)
        BC->dpc_tag_deferred++;
    else {
        BC->dpc_tag_other++;
        BC->dpc_tag_last_other = tag;
    }
}

VOID NTAPI e1k_handle_interrupt(NDIS_HANDLE ctx)
{
    adapter_t *a = ctx;
    cr_u32 outer = bc_enter(CR_C_DPC);

    dpc_tag(a);
    BC->dpc_runs++;
    bc_tsc(&BC->dpc_tsc_lo, &BC->dpc_tsc_hi);
    if ((BC->dpc_runs & 1023u) == 1)
        BC->imr_dpc = bc_imr();
    crumbs_flush_where();
    e1k_dpc_body(a, CR_C_DPC);
    bc_leave(CR_C_DPC, outer);
    if ((BC->dpc_runs & 15u) == 0)
        crumbs_flush_hot();
}
