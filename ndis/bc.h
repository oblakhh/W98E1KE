/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * bc.h - the driver's breadcrumb stores (ndis/design.md "Breadcrumbs"):
 * where each context is, with the time stamp counter, in the block of
 * crumbs.h. Plain stores, no locks: the ISR writes only its own fields
 * (where_isr, the isr_* counters, icr[]), everything else runs serialized
 * by NDIS. The cost is a few stores and one rdtsc per place.
 */
#ifndef E1K_BC_H
#define E1K_BC_H

#include "crumbs.h"
#include "io.h"
#include "log.h"

#define BC (e1k_cr)

static __inline__ void bc_tsc(volatile cr_u32 *lo, volatile cr_u32 *hi)
{
    unsigned long long t = e1k_rdtsc();
    *lo = (cr_u32)t;
    *hi = (cr_u32)(t >> 32);
}

static __inline__ unsigned bc_eflags(void)
{
    unsigned f;
    __asm__ __volatile__("pushfl; popl %0" : "=r"(f));
    return f;
}

/* interrupts off on this CPU, returning the flags to restore */
static __inline__ unsigned bc_irq_save(void)
{
    unsigned f;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(f) : : "memory");
    return f;
}

static __inline__ void bc_irq_restore(unsigned f)
{
    __asm__ __volatile__("pushl %0; popfl" : : "r"(f) : "memory", "cc");
}

/* the interrupt flag a context runs with, as a bit per context */
static __inline__ void bc_if_seen(cr_u32 ctx)
{
    BC->if_seen |= 1u << (2 * ctx + ((bc_eflags() & 0x200u) ? 1 : 0));
}

/* the PICs' interrupt mask registers (OCW1 read: no side effect), as
 * (A1h << 8 | 21h) with bit 16 set: whether NDIS masks the line */
static __inline__ cr_u32 bc_imr(void)
{
    return (cr_u32)e1k_inb(0xA1) << 8 | e1k_inb(0x21) | 0x10000u;
}

static __inline__ cr_u32 bc_esp(void)
{
    cr_u32 sp;
    __asm__ __volatile__("movl %%esp, %0" : "=r"(sp));
    return sp;
}

/* how deep below the outermost serialized handler's entry the stack is
 * here: at every place, every log line and every delay_us; never from the
 * ISR (it neither logs nor waits), whose stack is tracked apart */
static __inline__ void bc_stack_sample(void)
{
    cr_u32 used = BC->esp_outer - bc_esp();

    if (BC->depth && used < 0x10000u && used > BC->esp_used_max)
        BC->esp_used_max = used;
}

/* the main context's place (per-frame places: no history) */
static __inline__ void bc_place(cr_u32 ctx, cr_u32 step)
{
    BC->where_main = CR_PLACE(ctx, step);
    BC->seq++;
    bc_tsc(&BC->main_tsc_lo, &BC->main_tsc_hi);
    bc_stack_sample();
}

/* a place with an entry in the history */
static __inline__ void bc_event(cr_u32 ctx, cr_u32 step)
{
    cr_u32 n = BC->where_n++ % CR_WHERE_HIST;

    bc_place(ctx, step);
    BC->where[n].place = CR_PLACE(ctx, step);
    BC->where[n].tsc_lo = BC->main_tsc_lo;
    BC->where[n].tsc_hi = BC->main_tsc_hi;
    BC->where[n].depth = BC->depth;
}

/* Is a serialized handler running inside another one acceptable? NDIS may
 * call MiniportSend, -TransferData, -Query and -Set from within a
 * protocol's receive, send-complete or status handler, i.e. inside the
 * DPC, CheckForHang, the lost-DPC timer (when it runs a lost DPC) or a
 * reset; nothing else nests. */
static __inline__ int bc_nest_ok(cr_u32 outer, cr_u32 inner)
{
    if (inner != CR_C_SEND && inner != CR_C_TD && inner != CR_C_QUERY && inner != CR_C_SET)
        return 0;
    return outer == CR_C_DPC || outer == CR_C_CHK || outer == CR_C_RESET ||
           outer == CR_C_INIT || outer == CR_C_TIMER;
}

/* the entry's bookkeeping: nesting, the stack, the interrupt flag */
static __inline__ cr_u32 bc_enter_common(cr_u32 ctx)
{
    cr_u32 outer = BC->where_main, sp = bc_esp();

    if (BC->depth) {
        BC->nest++;
        BC->nest_last = ((outer >> 8) & 0xFFu) << 8 | ctx;
        if (!bc_nest_ok((outer >> 8) & 0xFFu, ctx))
            BC->nest_bad++;
    } else {
        BC->esp_outer = sp;
    }
    BC->esp_at_where = sp;
    if (sp < BC->esp_min_main)
        BC->esp_min_main = sp;
    BC->depth++;
    bc_if_seen(ctx);
    return outer;
}

/* a serialized handler starts; returns the place to give back at its end */
static __inline__ cr_u32 bc_enter(cr_u32 ctx)
{
    cr_u32 outer = bc_enter_common(ctx);

    bc_event(ctx, CR_S_ENTER);
    return outer;
}

/* the same without an entry in the history (the timer, 20 times a second) */
static __inline__ cr_u32 bc_enter_quiet(cr_u32 ctx)
{
    cr_u32 outer = bc_enter_common(ctx);

    bc_place(ctx, CR_S_ENTER);
    return outer;
}

static __inline__ void bc_leave_quiet(cr_u32 ctx, cr_u32 outer)
{
    bc_place(ctx, CR_S_EXIT);
    if (BC->depth)
        BC->depth--;
    if (BC->depth)
        BC->where_main = outer;
}

static __inline__ void bc_leave(cr_u32 ctx, cr_u32 outer)
{
    bc_event(ctx, CR_S_EXIT);
    if (BC->depth)
        BC->depth--;
    /* nested: the outer handler's place again */
    if (BC->depth)
        BC->where_main = outer;
}

/* the ISR's stack */
static __inline__ void bc_isr_esp(void)
{
    cr_u32 sp = bc_esp();

    BC->esp_isr = sp;
    if (sp < BC->esp_min_isr)
        BC->esp_min_isr = sp;
}

/* the ISR's own place */
static __inline__ void bc_isr_place(cr_u32 step)
{
    BC->where_isr = CR_PLACE(CR_C_ISR, step);
    bc_tsc(&BC->isr_tsc_lo, &BC->isr_tsc_hi);
}

#endif
