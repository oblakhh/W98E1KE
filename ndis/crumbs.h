/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * crumbs.h - the breadcrumbs: a crash-survivable state block beside the
 * log ring (ndis/design.md section 13, "Breadcrumbs"). The driver keeps
 * counters, the place each context is at, the last ICR values and the
 * fingerprints of the ring's text pages in it with plain stores; after a
 * hang and a reset-button restart E1KPM.EXE finds it in physical memory
 * (tools/README.md) and E1KLOG.EXE /c shows it while Windows runs.
 *
 * This header is the layout contract of three programs: the driver
 * (MinGW, ILP32), E1KLOG.EXE (MinGW, Win32) and E1KPM.EXE (Open Watcom,
 * 16-bit DOS, where int is 16 bits and long 32), and of the host test.
 * Every field is a cr_u32; a change of the layout changes CR_LAYOUT.
 */
#ifndef E1K_CRUMBS_H
#define E1K_CRUMBS_H

#if defined(__WATCOMC__) && !defined(__386__)
typedef unsigned long cr_u32;
#else
typedef unsigned int cr_u32;
#endif

#define CR_LAYOUT        3u
#define CR_ICR_HIST      16u          /* last ICR values the ISR claimed */
#define CR_WHERE_HIST    32u          /* last handler entries and exits */
#define CR_PIECES        17u          /* 64 KiB of text spans at most 17 pages */
#define CR_PAGE          4096u
#define CR_TEXT_SIZE     65536u       /* the ring's text (LOG_RING_SIZE) */

/* The signature's four words, written at run time (log_init) and never
 * present as one run of bytes in the driver's image or in E1KPM.EXE,
 * so that a copy of a file in a disk cache is not taken for the block:
 * "E1K!" "CRUM" "BS\0\1" and the build id (crumbs_build_id). */
#define CR_SIG0          0x214B3145u
#define CR_SIG1          0x4D555243u
#define CR_SIG2          0x01005342u

/* contexts (the high byte of a place) */
#define CR_C_ISR         0x01u
#define CR_C_DPC         0x02u        /* MiniportHandleInterrupt */
#define CR_C_SEND        0x03u
#define CR_C_TD          0x04u        /* MiniportTransferData */
#define CR_C_CHK         0x05u        /* MiniportCheckForHang */
#define CR_C_RESET       0x06u
#define CR_C_QUERY       0x07u
#define CR_C_SET         0x08u
#define CR_C_INIT        0x09u
#define CR_C_HALT        0x0Au
#define CR_C_SHUTDOWN    0x0Bu
#define CR_C_SYNC        0x0Cu        /* inside NdisMSynchronizeWithInterrupt (if_seen only) */
#define CR_C_TIMER       0x0Du        /* the lost-DPC timer (NdisMSetPeriodicTimer) */
#define CR_C_MAX         0x0Du

/* steps (the low byte of a place) */
#define CR_S_ENTER       0x01u
#define CR_S_EXIT        0x02u
#define CR_S_LINK        0x03u        /* e1k_link_update (pch2: the link-up work) */
#define CR_S_LINK_DONE   0x04u
#define CR_S_STATUS      0x05u        /* NdisMIndicateStatus(Complete) */
#define CR_S_STATUS_DONE 0x06u
#define CR_S_TXC         0x07u        /* NdisMSendComplete */
#define CR_S_TXC_DONE    0x08u
#define CR_S_RESAVAIL    0x09u        /* NdisMSendResourcesAvailable */
#define CR_S_RESAVAIL_DONE 0x0Au
#define CR_S_IND         0x0Bu        /* EthFilterDprIndicateReceive */
#define CR_S_IND_DONE    0x0Cu
#define CR_S_INDC        0x0Du        /* EthFilterDprIndicateReceiveComplete */
#define CR_S_INDC_DONE   0x0Eu
#define CR_S_RXO         0x0Fu
#define CR_S_IRQ_ON      0x10u        /* NdisMSynchronizeWithInterrupt, IMS */
#define CR_S_IRQ_ON_DONE 0x11u
#define CR_S_IRQ_OFF     0x12u
#define CR_S_IRQ_OFF_DONE 0x13u
#define CR_S_HW          0x14u        /* core/: a reset, bring-up or stop */
#define CR_S_HW_DONE     0x15u
#define CR_S_KICK        0x16u        /* the TDT write */
#define CR_S_RX          0x17u        /* the receive ring walk */
#define CR_S_RX_DONE     0x18u
#define CR_S_STATS       0x19u
#define CR_S_LOST_DPC    0x1Au        /* CheckForHang runs a lost HandleInterrupt */
#define CR_S_CLAIM       0x1Bu        /* ISR: claimed */
#define CR_S_FOREIGN     0x1Cu        /* ISR: not ours */
#define CR_S_MASKED      0x1Du        /* ISR: called while the driver holds the mask */
#define CR_S_HEAL        0x1Eu        /* ISR: IMS found set while masked, claimed */
#define CR_S_RETRY       0x1Fu        /* CheckForHang retries a failed reset's bring-up */
#define CR_S_RETRY_DONE  0x20u
#define CR_S_TMR_LATE    0x21u        /* the timer called over twice its period after the last call */
#define CR_S_MAX         0x21u

#define CR_PLACE(c, s)   (((cr_u32)(c) << 8) | (cr_u32)(s))

/* one page's worth of the ring's text: where in its physical page it
 * lies and what it holds (fingerprints kept current by every log line) */
struct cr_piece {
    cr_u32 text_off;   /* first byte of the text in this piece */
    cr_u32 len;        /* bytes of text in this piece */
    cr_u32 page_off;   /* offset of text_off in its page (0 but for the first) */
    cr_u32 written;    /* nonzero once a byte of the piece was written */
    cr_u32 sample;     /* the piece's first 4 bytes, little endian */
    cr_u32 hash_a;     /* sum of (byte + 1) * cr_ma(page offset), mod 2^32 */
    cr_u32 hash_b;     /* the same with cr_mb */
};

struct cr_icr {
    cr_u32 icr, tsc_lo, tsc_hi, isr_call;
};

struct cr_where {
    cr_u32 place, tsc_lo, tsc_hi, depth;
};

struct e1k_crumbs {
    /* header: written by log_init and MiniportInitialize, then constant
     * (hdr_sum covers sig to boot_seq) */
    cr_u32 sig[4];
    cr_u32 layout;          /* CR_LAYOUT */
    cr_u32 size;            /* sizeof (struct e1k_crumbs) */
    cr_u32 self_va;         /* this block's linear address */
    cr_u32 ring_va;         /* struct log_ring's linear address */
    cr_u32 text_va;         /* the text's linear address (ring_va + 16) */
    cr_u32 text_size;       /* CR_TEXT_SIZE */
    cr_u32 npieces;
    cr_u32 tsc_per_us;      /* delay calibration (0 until delay_init) */
    cr_u32 boot_tsc_lo, boot_tsc_hi; /* TSC at log_init */
    cr_u32 boot_seq;        /* PmBoot from the registry, +1 per MiniportInitialize */
    cr_u32 hdr_sum;
    cr_u32 version[4];      /* the first 16 characters of "0.0.1-dev.xyz" */

    /* the hot line: where each context is, flushed most often */
    cr_u32 seq;             /* bumped by every place update of the main context */
    cr_u32 where_main;      /* the serialized handlers (and nested sends) */
    cr_u32 main_tsc_lo, main_tsc_hi;
    cr_u32 where_isr;
    cr_u32 isr_tsc_lo, isr_tsc_hi;
    cr_u32 delay_us;        /* a delay_us in progress (0: none) */
    cr_u32 delay_tsc_lo, delay_tsc_hi;
    cr_u32 depth;           /* serialized handlers active (nesting) */
    cr_u32 mmio_last;       /* last register of the main context, bit 31 = write */
    cr_u32 mmio_last_isr;
    cr_u32 log_head;        /* the ring's head (bytes ever logged) */
    cr_u32 if_seen;         /* bit 2c: IF=0 seen in context c, bit 2c+1: IF=1 */
    cr_u32 flush;           /* 1: clflush in use */
    /* the stack (ESP; minimums start at 0xFFFFFFFF) */
    cr_u32 esp_at_where;    /* at the latest serialized handler's entry */
    cr_u32 esp_min_main;    /* the lowest of those */
    cr_u32 esp_isr;         /* at the latest ISR entry */
    cr_u32 esp_min_isr;
    cr_u32 esp_outer;       /* at the entry of the outermost handler running (depth 1) */
    cr_u32 esp_used_max;    /* most bytes below esp_outer seen at a place */

    /* counters */
    cr_u32 isr_calls, isr_claimed, isr_masked, isr_foreign, isr_ones;
    cr_u32 masked_run, masked_run_max;
    cr_u32 storm_checks, storm_heals, storm_ims, storm_status;
    cr_u32 dpc_runs, dpc_stopped, lost_dpcs;
    cr_u32 sends, send_resources, send_fail, send_completes, res_avail;
    cr_u32 rx_desc, rx_indicated, rx_complete, rx_bad, rxo;
    cr_u32 td_calls, td_bytes;
    cr_u32 link_updates, link_changes, status_ind;
    cr_u32 chk_calls, hangs, resets, reset_fail;
    cr_u32 irq_on, irq_off;
    cr_u32 nest, nest_bad, nest_last;   /* outer << 8 | inner */
    cr_u32 log_lines;

    /* snapshots */
    cr_u32 last_icr, last_icr_tsc_lo, last_icr_tsc_hi;
    cr_u32 snap_dpc;        /* dpc_runs at the register snapshot */
    cr_u32 hw_rdh, hw_rdt, hw_tdh, hw_tdt;
    cr_u32 rx_ntc, rdt_written, tx_ntc, tx_ntu, tdt_written;
    cr_u32 tx_pending, tx_res_needed;
    cr_u32 irq_enabled, stopped, link_up, media; /* irq_enabled: as the driver sets it */
    cr_u32 dpc_tsc_lo, dpc_tsc_hi, chk_tsc_lo, chk_tsc_hi;
    cr_u32 send_tsc_lo, send_tsc_hi, rx_tsc_lo, rx_tsc_hi;
    cr_u32 imr_isr, imr_dpc, imr_sync; /* the 8259 pair's mask (A1h << 8 | 21h) | 1 << 16 */

    /* the lost-DPC timer (ndis/design.md section 4) */
    cr_u32 tmr_calls;       /* callbacks */
    cr_u32 tmr_idle;        /* callbacks with no adapter (after MiniportHalt) or a stopped one */
    cr_u32 tmr_intervals;   /* intervals measured (not across a halt) */
    cr_u32 tmr_min_us, tmr_max_us; /* their lengths */
    cr_u32 tmr_sum_lo, tmr_sum_hi; /* their sum in us, 64 bits (cr_sum_add, cr_mean) */
    cr_u32 tmr_late;        /* intervals over twice the period */
    cr_u32 tmr_max_tsc_lo, tmr_max_tsc_hi; /* the callback that ended the longest */
    cr_u32 tmr_tsc_lo, tmr_tsc_hi;  /* the latest callback */
    cr_u32 tmr_lock;        /* NDIS block +2Ch (dword: the lock byte is +2Dh) in the latest callback */
    cr_u32 tmr_tag;         /* NDIS block +394h then (who took the lock) */
    cr_u32 lost_fast;       /* lost HandleInterrupts run by the timer */
    cr_u32 dpc_pending_tsc_lo, dpc_pending_tsc_hi; /* when the ISR set dpc_pending */
    /* the lock's holder tag (NDIS block +394h) seen by HandleInterrupt */
    cr_u32 dpc_tag_direct;  /* 000A0339h: ndisMDpc */
    cr_u32 dpc_tag_deferred; /* 000A03A4h: ndisMDpcTimer (a DPC deferred for the lock) */
    cr_u32 dpc_tag_other, dpc_tag_last_other;
    /* NDIS's state at the latest lost DPC, first look of its episode */
    cr_u32 lost_n;          /* episodes recorded */
    cr_u32 lost_ctx;        /* the context that found it (CR_C_TIMER, CR_C_CHK) */
    cr_u32 lost_tsc_lo, lost_tsc_hi;
    cr_u32 lost_age_us;     /* since the ISR set dpc_pending */
    cr_u32 lost_isr_calls;  /* isr_calls then */
    cr_u32 lost_icr;        /* icr_pending then */
    cr_u32 nb_flags;        /* NDIS block +3Ch */
    cr_u32 nb_lock;         /* +2Ch (dword; +2Dh is the lock byte) */
    cr_u32 nb_tag;          /* +394h */
    cr_u32 nb_dpcq;         /* +19Ch: the deferred DPC work queue's head */
    cr_u32 nb_tmrq;         /* +1BCh: the deferred timer work queue's head */
    cr_u32 nb_intr;         /* +38h: the NDIS_MINIPORT_INTERRUPT */
    cr_u32 intr_state;      /* its +16h (DPC inserted) | +38h (DpcCount) << 8 | 1 << 16 if +38h is ours */
    cr_u32 intr_event;      /* its +28h (the DPC's VMM global event) */
    /* MiniportReset's bring-up retried by CheckForHang (ndis/design.md section 9) */
    cr_u32 reset_retries, reset_retry_ok;

    cr_u32 icr_n;           /* entries ever written to icr[] */
    struct cr_icr icr[CR_ICR_HIST];
    cr_u32 where_n;
    struct cr_where where[CR_WHERE_HIST];

    struct cr_piece piece[CR_PIECES];
};

/* the fingerprint multipliers, by offset in the page (j < 4096); odd, so
 * that a change of one byte always changes both sums */
static __inline cr_u32 cr_ma(cr_u32 j)
{
    return (j * 0x9E3779B1u + 0x85EBCA77u) | 1u;
}

static __inline cr_u32 cr_mb(cr_u32 j)
{
    return (j * 0xC2B2AE3Du + 0x27D4EB2Fu) | 1u;
}

/* sum += v over two words, the carry into hi */
static __inline void cr_sum_add(volatile cr_u32 *lo, volatile cr_u32 *hi, cr_u32 v)
{
    cr_u32 o = *lo;

    *lo = o + v;
    if (*lo < o)
        (*hi)++;
}

/* (hi:lo) / d with 32-bit operations only (no __udivdi3 in the driver,
 * no 64-bit type in E1KPM.EXE): bit by bit; 0xFFFFFFFF when the quotient
 * does not fit, 0 when d is 0 */
static __inline cr_u32 cr_mean(cr_u32 lo, cr_u32 hi, cr_u32 d)
{
    cr_u32 r = 0, q = 0, top;
    int i;

    if (!d)
        return 0;
    if (hi >= d)
        return 0xFFFFFFFFu;
    r = hi;
    for (i = 31; i >= 0; i--) {
        top = r >> 31;
        r = r << 1 | ((lo >> i) & 1u);
        q <<= 1;
        if (top || r >= d) {
            r -= d;
            q |= 1u;
        }
    }
    return q;
}

/* the header's checksum: sig through boot_seq */
static __inline cr_u32 cr_hdr_sum(const volatile struct e1k_crumbs *c)
{
    const volatile cr_u32 *w = (const volatile cr_u32 *)c;
    cr_u32 s = 0x5EED1E1Bu, i;

    for (i = 0; i < 15; i++)
        s = (s ^ w[i]) * 0x01000193u + i;
    return s;
}

/* Lay out the pieces for text at linear address text_va and fingerprint
 * the text as it is (zeros at log_init). */
static __inline void cr_pieces_init(volatile struct e1k_crumbs *c, cr_u32 text_va,
                                    const unsigned char *text)
{
    cr_u32 p = 0, t = 0, j, k;

    while (t < CR_TEXT_SIZE && p < CR_PIECES) {
        volatile struct cr_piece *q = &c->piece[p];
        cr_u32 off = (text_va + t) & (CR_PAGE - 1);
        cr_u32 len = CR_PAGE - off;
        cr_u32 ha = 0, hb = 0, wr = 0;
        if (len > CR_TEXT_SIZE - t)
            len = CR_TEXT_SIZE - t;
        for (k = 0; k < len; k++) {
            j = off + k;
            ha += ((cr_u32)text[t + k] + 1u) * cr_ma(j);
            hb += ((cr_u32)text[t + k] + 1u) * cr_mb(j);
            wr |= text[t + k];
        }
        q->text_off = t;
        q->len = len;
        q->page_off = off;
        q->written = wr != 0;
        q->sample = (cr_u32)text[t] | (cr_u32)text[t + 1] << 8 | (cr_u32)text[t + 2] << 16 |
                    (cr_u32)text[t + 3] << 24;
        q->hash_a = ha;
        q->hash_b = hb;
        t += len;
        p++;
    }
    c->npieces = p;
}

/* text[t] goes from old to new: the piece's fingerprints follow. The
 * caller stores the byte itself. */
static __inline void cr_text_store(volatile struct e1k_crumbs *c, cr_u32 t, unsigned char old,
                                   unsigned char nw)
{
    cr_u32 first = c->piece[0].len, p, j, k;
    volatile struct cr_piece *q;

    p = t < first ? 0 : 1 + ((t - first) >> 12);
    q = &c->piece[p];
    k = t - q->text_off;
    j = q->page_off + k;
    q->hash_a += ((cr_u32)nw - (cr_u32)old) * cr_ma(j);
    q->hash_b += ((cr_u32)nw - (cr_u32)old) * cr_mb(j);
    q->written = 1;
    if (k < 4)
        q->sample = (q->sample & ~((cr_u32)0xFFu << (8 * k))) | ((cr_u32)nw << (8 * k));
}

#endif
