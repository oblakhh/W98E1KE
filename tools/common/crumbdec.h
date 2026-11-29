/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * crumbdec.h - the breadcrumbs (ndis/crumbs.h) as text, for E1KLOG.EXE /c
 * (Win32, no C runtime) and E1KPM.EXE (16-bit DOS): every line goes to
 * the caller's cd_out(), so neither needs printf here. Header only: the
 * including file defines cd_out() before including it.
 *
 *   void cd_out(const char *line);         one line, without line end
 *   cd_dump(const struct e1k_crumbs *c);   the whole block
 *
 * Times are shown relative to the newest time stamp in the block (the
 * last thing the driver did), in seconds: "-0.000123" is 123 us before it.
 */
#ifndef E1K_CRUMBDEC_H
#define E1K_CRUMBDEC_H

#include "crumbs.h"

static void cd_out(const char *line);

/* ---- a line --------------------------------------------------------------- */

static char cd_buf[256];
static unsigned cd_n;

static void cd_begin(void)
{
    const char *p = "crumbs: ";
    cd_n = 0;
    while (*p)
        cd_buf[cd_n++] = *p++;
}

static void cd_s(const char *s)
{
    while (*s && cd_n < sizeof cd_buf - 1)
        cd_buf[cd_n++] = *s++;
}

static void cd_end(void)
{
    cd_buf[cd_n] = 0;
    cd_out(cd_buf);
}

static void cd_u(cr_u32 v)
{
    char t[12];
    int i = 0;
    do {
        t[i++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v);
    while (i && cd_n < sizeof cd_buf - 1)
        cd_buf[cd_n++] = t[--i];
}

static void cd_x(cr_u32 v, int digits)
{
    int i;
    for (i = digits - 1; i >= 0 && cd_n < sizeof cd_buf - 1; i--)
        cd_buf[cd_n++] = "0123456789abcdef"[(int)((v >> (4 * i)) & 15u)];
}

static void cd_su(const char *s, cr_u32 v) { cd_s(s); cd_u(v); }

/* ---- time ------------------------------------------------------------------ */

static unsigned long long cd_newest;
static cr_u32 cd_tpu;

static unsigned long long cd_t64(cr_u32 lo, cr_u32 hi)
{
    return (unsigned long long)hi << 32 | lo;
}

static void cd_newer(cr_u32 lo, cr_u32 hi)
{
    unsigned long long t = cd_t64(lo, hi);
    if (t > cd_newest)
        cd_newest = t;
}

/* " at -S.UUUUUU s", or " (never)" */
static void cd_at(cr_u32 lo, cr_u32 hi)
{
    unsigned long long t = cd_t64(lo, hi), us;
    cr_u32 s, f;
    int i;
    char d[6];

    if (!t) {
        cd_s(" (never)");
        return;
    }
    if (t > cd_newest || !cd_tpu) {
        cd_s(" at tsc ");
        cd_x(hi, 8);
        cd_x(lo, 8);
        return;
    }
    us = (cd_newest - t) / cd_tpu;
    s = (cr_u32)(us / 1000000u);
    f = (cr_u32)(us % 1000000u);
    cd_s(" at -");
    cd_u(s);
    cd_s(".");
    for (i = 5; i >= 0; i--) {
        d[i] = (char)('0' + (int)(f % 10u));
        f /= 10u;
    }
    for (i = 0; i < 6; i++) {
        char c[2];
        c[0] = d[i];
        c[1] = 0;
        cd_s(c);
    }
    cd_s(" s");
}

/* ---- names ------------------------------------------------------------------ */

static const char *cd_ctx(cr_u32 c)
{
    static const char *const n[] = { "-", "ISR", "HandleInterrupt", "Send", "TransferData",
                                     "CheckForHang", "Reset", "Query", "Set", "Initialize",
                                     "Halt", "Shutdown", "Synchronize", "Timer" };
    return c <= CR_C_MAX ? n[(int)c] : "?";
}

static const char *cd_step(cr_u32 s)
{
    static const char *const n[] = {
        "-", "enter", "exit", "link update", "link update done", "status indication",
        "status indication done", "NdisMSendComplete", "NdisMSendComplete done",
        "NdisMSendResourcesAvailable", "NdisMSendResourcesAvailable done",
        "EthFilterDprIndicateReceive", "EthFilterDprIndicateReceive done",
        "...IndicateReceiveComplete", "...IndicateReceiveComplete done", "RXO: RDT again",
        "interrupts on (IMS)", "interrupts on done", "interrupts off (IMC)",
        "interrupts off done", "core/ reset or bring-up", "core/ done", "TDT write",
        "receive ring walk", "receive ring walk done", "statistics", "lost HandleInterrupt run",
        "claimed", "not ours", "called while masked", "IMS set while masked: claimed",
        "bring-up retry after a failed reset", "bring-up retry done",
        "called late (over twice its period)" };
    return s <= CR_S_MAX ? n[(int)s] : "?";
}

static void cd_place(cr_u32 p)
{
    if (!p) {
        cd_s("none");
        return;
    }
    cd_s(cd_ctx((p >> 8) & 0xFFu));
    cd_s(": ");
    cd_s(cd_step(p & 0xFFu));
}

static const char *cd_reg(cr_u32 r)
{
    switch ((unsigned)(r & 0x1FFFFu)) {
    case 0x00000: return "CTRL";
    case 0x00008: return "STATUS";
    case 0x00018: return "CTRL_EXT";
    case 0x00020: return "MDIC";
    case 0x000C0: return "ICR";
    case 0x000C4: return "ITR";
    case 0x000C8: return "ICS";
    case 0x000D0: return "IMS";
    case 0x000D8: return "IMC";
    case 0x00100: return "RCTL";
    case 0x00400: return "TCTL";
    case 0x00F00: return "EXTCNF_CTRL";
    case 0x02810: return "RDH";
    case 0x02818: return "RDT";
    case 0x03810: return "TDH";
    case 0x03818: return "TDT";
    case 0x05B54: return "FWSM";
    default: return (r & 0x1FFFFu) >= 0x04000u && (r & 0x1FFFFu) < 0x04100u ? "statistics" : "";
    }
}

static void cd_regs(const char *what, cr_u32 r)
{
    cd_s(what);
    cd_x(r & 0x1FFFFu, 5);
    if (*cd_reg(r)) {
        cd_s(" (");
        cd_s(cd_reg(r));
        cd_s(")");
    }
    cd_s(r & 0x80000000u ? " write" : " read");
}

static void cd_icr_bits(cr_u32 icr)
{
    static const char *const n[8] = { "TXDW", "TXQE", "LSC", "RXSEQ", "RXDMT0", "b5", "RXO",
                                      "RXT0" };
    int i;
    for (i = 0; i < 8; i++)
        if (icr & (1u << i)) {
            cd_s(" ");
            cd_s(n[i]);
        }
    if (icr & 0x7FFFFF00u) {
        cd_s(" +");
        cd_x(icr & 0x7FFFFF00u, 8);
    }
    if (icr & 0x80000000u)
        cd_s(" INT_ASSERTED");
}

static const char *cd_if(cr_u32 seen, unsigned ctx)
{
    unsigned b = (unsigned)((seen >> (2 * ctx)) & 3u);
    return b == 1 ? "off" : b == 2 ? "on" : b == 3 ? "both" : "-";
}

/* ---- the block ------------------------------------------------------------- */

static void cd_dump(const struct e1k_crumbs *c)
{
    unsigned i, n;
    char ver[17];

    cd_tpu = c->tsc_per_us;
    cd_newest = 0;
    cd_newer(c->main_tsc_lo, c->main_tsc_hi);
    cd_newer(c->isr_tsc_lo, c->isr_tsc_hi);
    cd_newer(c->dpc_tsc_lo, c->dpc_tsc_hi);
    cd_newer(c->chk_tsc_lo, c->chk_tsc_hi);
    cd_newer(c->send_tsc_lo, c->send_tsc_hi);
    cd_newer(c->rx_tsc_lo, c->rx_tsc_hi);
    cd_newer(c->last_icr_tsc_lo, c->last_icr_tsc_hi);
    cd_newer(c->tmr_tsc_lo, c->tmr_tsc_hi);
    if (c->delay_us)
        cd_newer(c->delay_tsc_lo, c->delay_tsc_hi);

    for (i = 0; i < 16; i++)
        ver[i] = ((const char *)c->version)[i];
    ver[16] = 0;
    cd_begin();
    cd_s("block at "); cd_x(c->self_va, 8);
    cd_su(", layout ", c->layout); cd_s(", build "); cd_s(ver);
    cd_s(" (id "); cd_x(c->sig[3], 8); cd_s(")");
    cd_su(", boot ", c->boot_seq);
    cd_su(", ", c->tsc_per_us); cd_s(" TSC ticks/us, clflush ");
    cd_s(c->flush ? "on" : "off");
    cd_end();
    cd_begin();
    cd_su("log: ", c->log_head); cd_su(" bytes in ", c->log_lines);
    cd_s(" lines; ring at "); cd_x(c->ring_va, 8); cd_s(", text at "); cd_x(c->text_va, 8);
    cd_su(" in ", c->npieces); cd_s(" pages");
    cd_end();
    cd_begin();
    cd_s("the times below are before the newest time stamp, tsc ");
    cd_x((cr_u32)(cd_newest >> 32), 8); cd_x((cr_u32)cd_newest, 8);
    cd_su(" (", (cr_u32)((cd_newest - cd_t64(c->boot_tsc_lo, c->boot_tsc_hi)) /
                         (cd_tpu ? cd_tpu : 1u) / 1000000u));
    cd_s(" s after the driver's start)");
    cd_end();

    cd_begin();
    cd_s("main context: "); cd_place(c->where_main); cd_at(c->main_tsc_lo, c->main_tsc_hi);
    cd_su(", depth ", c->depth); cd_su(", seq ", c->seq);
    cd_end();
    cd_begin();
    cd_s("ISR: "); cd_place(c->where_isr); cd_at(c->isr_tsc_lo, c->isr_tsc_hi);
    cd_end();
    cd_begin();
    if (c->delay_us) {
        cd_su("in delay_us(", c->delay_us); cd_s("), started");
        cd_at(c->delay_tsc_lo, c->delay_tsc_hi);
    } else {
        cd_s("no delay_us in progress");
    }
    cd_regs("; last register: main ", c->mmio_last);
    cd_regs(", ISR ", c->mmio_last_isr);
    cd_end();
    cd_begin();
    cd_s("interrupt flag: ISR "); cd_s(cd_if(c->if_seen, CR_C_ISR));
    cd_s(", Synchronize "); cd_s(cd_if(c->if_seen, CR_C_SYNC));
    cd_s(", HandleInterrupt "); cd_s(cd_if(c->if_seen, CR_C_DPC));
    cd_s(", CheckForHang "); cd_s(cd_if(c->if_seen, CR_C_CHK));
    cd_s(", Send "); cd_s(cd_if(c->if_seen, CR_C_SEND));
    cd_s(", Reset "); cd_s(cd_if(c->if_seen, CR_C_RESET));
    cd_s(", Timer "); cd_s(cd_if(c->if_seen, CR_C_TIMER));
    cd_s("; PIC masks (A1h,21h) in ISR "); cd_x(c->imr_isr & 0xFFFFu, 4);
    cd_s(", Synchronize "); cd_x(c->imr_sync & 0xFFFFu, 4);
    cd_s(", HandleInterrupt "); cd_x(c->imr_dpc & 0xFFFFu, 4);
    cd_end();

    cd_begin();
    cd_s("stack: ESP at the latest handler entry "); cd_x(c->esp_at_where, 8);
    cd_s(" (lowest "); cd_x(c->esp_min_main, 8);
    cd_s("), outermost entry "); cd_x(c->esp_outer, 8);
    cd_su(", at most ", c->esp_used_max); cd_s(" bytes below it; ISR ");
    cd_x(c->esp_isr, 8); cd_s(" (lowest "); cd_x(c->esp_min_isr, 8); cd_s(")");
    cd_end();

    cd_begin();
    cd_su("ISR: calls ", c->isr_calls); cd_su(", claimed ", c->isr_claimed);
    cd_su(", while masked ", c->isr_masked); cd_su(" (now ", c->masked_run);
    cd_su(" in a row, at most ", c->masked_run_max); cd_su("), not ours ", c->isr_foreign);
    cd_su(", ICR all ones ", c->isr_ones);
    cd_end();
    cd_begin();
    cd_su("ISR: IMS checked while masked ", c->storm_checks);
    cd_su(", found set and claimed ", c->storm_heals);
    cd_s(" (last IMS "); cd_x(c->storm_ims, 8); cd_s(", ICR "); cd_x(c->storm_status, 8);
    cd_s(")");
    cd_end();
    cd_begin();
    cd_su("HandleInterrupt: runs ", c->dpc_runs); cd_at(c->dpc_tsc_lo, c->dpc_tsc_hi);
    cd_su("; on a stopped adapter ", c->dpc_stopped);
    cd_su(", lost and run by the timer ", c->lost_fast);
    cd_su(", by CheckForHang ", c->lost_dpcs);
    cd_s("; dpc_pending set"); cd_at(c->dpc_pending_tsc_lo, c->dpc_pending_tsc_hi);
    cd_end();
    cd_begin();
    cd_su("HandleInterrupt: lock tag ndisMDpc ", c->dpc_tag_direct);
    cd_su(", ndisMDpcTimer (deferred) ", c->dpc_tag_deferred);
    cd_su(", other ", c->dpc_tag_other);
    if (c->dpc_tag_other) {
        cd_s(" (last "); cd_x(c->dpc_tag_last_other, 8); cd_s(")");
    }
    cd_end();
    cd_begin();
    cd_su("timer: callbacks ", c->tmr_calls); cd_at(c->tmr_tsc_lo, c->tmr_tsc_hi);
    cd_su("; idle ", c->tmr_idle);
    if (c->tmr_intervals) {
        cd_su(", intervals ", c->tmr_intervals);
        cd_su(": min ", c->tmr_min_us); cd_su(" max ", c->tmr_max_us);
        cd_su(" mean ", cr_mean(c->tmr_sum_lo, c->tmr_sum_hi, c->tmr_intervals)); cd_s(" us");
        cd_s(" (the longest ended"); cd_at(c->tmr_max_tsc_lo, c->tmr_max_tsc_hi); cd_s(")");
    }
    cd_su(", late ", c->tmr_late);
    cd_s("; NDIS lock dword "); cd_x(c->tmr_lock, 8); cd_s(" tag "); cd_x(c->tmr_tag, 8);
    cd_end();
    cd_begin();
    if (c->lost_n) {
        cd_su("lost HandleInterrupt: episodes ", c->lost_n); cd_s(", the latest found by ");
        cd_s(cd_ctx(c->lost_ctx)); cd_at(c->lost_tsc_lo, c->lost_tsc_hi);
        cd_su(", ", c->lost_age_us); cd_s(" us after the ISR queued it");
        cd_su(" (ISR call ", c->lost_isr_calls); cd_s(", ICR pending ");
        cd_x(c->lost_icr, 8); cd_s(")");
        cd_end();
        cd_begin();
        cd_s("lost HandleInterrupt: NDIS block flags "); cd_x(c->nb_flags, 8);
        cd_s(", +2C "); cd_x(c->nb_lock, 8); cd_s(" (lock byte "); cd_x((c->nb_lock >> 8) & 0xFFu, 2);
        cd_s("), lock tag "); cd_x(c->nb_tag, 8);
        cd_s(", DPC queue "); cd_x(c->nb_dpcq, 8); cd_s(", timer queue "); cd_x(c->nb_tmrq, 8);
        cd_s("; interrupt "); cd_x(c->nb_intr, 8);
        cd_s(c->intr_state & 0x10000u ? " (ours)" : " (NOT ours)");
        cd_su(", DPC inserted ", c->intr_state & 0xFFu);
        cd_su(", DpcCount ", (c->intr_state >> 8) & 0xFFu);
        cd_s(", event "); cd_x(c->intr_event, 8);
    } else {
        cd_s("lost HandleInterrupt: none recorded");
    }
    cd_end();
    cd_begin();
    cd_su("CheckForHang: ", c->chk_calls); cd_at(c->chk_tsc_lo, c->chk_tsc_hi);
    cd_su("; hangs reported ", c->hangs); cd_su(", resets ", c->resets);
    cd_su(" (failed ", c->reset_fail); cd_s(")");
    cd_su(", bring-up retries ", c->reset_retries); cd_su(" (good ", c->reset_retry_ok);
    cd_s(")");
    cd_end();
    cd_begin();
    cd_su("send: ", c->sends); cd_at(c->send_tsc_lo, c->send_tsc_hi);
    cd_su("; resources ", c->send_resources); cd_su(", failed ", c->send_fail);
    cd_su(", completed ", c->send_completes); cd_su(", resources available ", c->res_avail);
    cd_end();
    cd_begin();
    cd_su("receive: descriptors ", c->rx_desc); cd_su(", indicated ", c->rx_indicated);
    cd_su(", batches ", c->rx_complete); cd_at(c->rx_tsc_lo, c->rx_tsc_hi);
    cd_su("; bad ", c->rx_bad); cd_su(", RXO ", c->rxo);
    cd_su(", TransferData ", c->td_calls); cd_su(" (", c->td_bytes); cd_s(" bytes)");
    cd_end();
    cd_begin();
    cd_su("link: updates ", c->link_updates); cd_su(", changes ", c->link_changes);
    cd_su(", status indications ", c->status_ind); cd_su("; up ", c->link_up);
    cd_su(", media connected ", c->media);
    cd_end();
    cd_begin();
    cd_su("interrupts on ", c->irq_on); cd_su(", off ", c->irq_off);
    cd_s("; irq_enabled now "); cd_x(c->irq_enabled, 8);
    cd_su(", stopped ", c->stopped);
    cd_su("; nested handlers ", c->nest); cd_su(" (unexpected ", c->nest_bad);
    cd_s(", last "); cd_s(cd_ctx((c->nest_last >> 8) & 0xFFu)); cd_s(" > ");
    cd_s(cd_ctx(c->nest_last & 0xFFu)); cd_s(")");
    cd_end();
    cd_begin();
    cd_su("rings at HandleInterrupt ", c->snap_dpc);
    cd_su(" or later: RDH ", c->hw_rdh); cd_su(" RDT ", c->hw_rdt);
    cd_su(" TDH ", c->hw_tdh); cd_su(" TDT ", c->hw_tdt);
    cd_su("; driver: rx next ", c->rx_ntc); cd_su(" RDT ", c->rdt_written);
    cd_su(", tx clean ", c->tx_ntc); cd_su(" use ", c->tx_ntu);
    cd_su(" TDT ", c->tdt_written); cd_su(" pending ", c->tx_pending);
    cd_su(", resources wanted ", c->tx_res_needed);
    cd_end();
    cd_begin();
    cd_s("last ICR claimed "); cd_x(c->last_icr, 8); cd_icr_bits(c->last_icr);
    cd_at(c->last_icr_tsc_lo, c->last_icr_tsc_hi);
    cd_end();

    n = c->icr_n < CR_ICR_HIST ? (unsigned)c->icr_n : CR_ICR_HIST;
    for (i = 0; i < n; i++) {
        const struct cr_icr *e = &c->icr[(unsigned)((c->icr_n - n + i) % CR_ICR_HIST)];
        cd_begin();
        cd_s("ICR "); cd_x(e->icr, 8); cd_icr_bits(e->icr);
        cd_su(", ISR call ", e->isr_call); cd_at(e->tsc_lo, e->tsc_hi);
        cd_end();
    }
    n = c->where_n < CR_WHERE_HIST ? (unsigned)c->where_n : CR_WHERE_HIST;
    for (i = 0; i < n; i++) {
        const struct cr_where *e = &c->where[(unsigned)((c->where_n - n + i) % CR_WHERE_HIST)];
        cd_begin();
        cd_s("place "); cd_place(e->place); cd_at(e->tsc_lo, e->tsc_hi);
        cd_su(", depth ", e->depth);
        cd_end();
    }
}

#endif
