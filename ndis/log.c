/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* log.c - see log.h; the breadcrumbs' placement, header and flushes */
#include <stdarg.h>
#include <stddef.h>
#include "bc.h"
#include "fmt.h"
#include "io.h"
#include "log.h"
#include "version.h"

/* explicitly initialised, like every variable of the driver, so that it
 * lands in .data: the image has no .bss (docs/toolchain.md "The image") */
struct log_area e1k_log_area = { { { 0 }, 0, LOG_RING_SIZE, { 0 } }, { 0 } };
volatile struct e1k_crumbs *e1k_cr = (volatile struct e1k_crumbs *)e1k_log_area.crumbs_space;
static int log_e9 = 0;
static unsigned flush_line = 0;      /* clflush's line size; 0: no clflush */

static void cpuid1(unsigned *ebx, unsigned *edx)
{
    unsigned a = 1, c = 0;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(*ebx), "+c"(c), "=d"(*edx));
}

/* clflush writes a line back and drops it from every cache; it touches no
 * FPU, MMX or SSE state (ndis/design.md "Breadcrumbs") */
static void flush_range(const volatile void *p, unsigned len)
{
    unsigned long a, end;

    if (!flush_line || !len)
        return;
    a = (unsigned long)p & ~(unsigned long)(flush_line - 1);
    end = (unsigned long)p + len;
    for (; a < end; a += flush_line)
        __asm__ __volatile__("clflush (%0)" : : "r"(a) : "memory");
}

void crumbs_flush_where(void)
{
    flush_range(&e1k_cr->seq, (unsigned)(offsetof(struct e1k_crumbs, isr_calls) -
                                         offsetof(struct e1k_crumbs, seq)));
}

void crumbs_flush_hot(void)
{
    flush_range(&e1k_cr->seq, (unsigned)(offsetof(struct e1k_crumbs, icr_n) -
                                         offsetof(struct e1k_crumbs, seq)));
}

void crumbs_flush_all(void)
{
    flush_range(e1k_cr, sizeof *e1k_cr);
}

/* a 32-bit FNV-1a of the version and build label: the signature's last
 * word, so that E1KPM.EXE names the build a block came from */
static cr_u32 build_id(const char *s)
{
    cr_u32 h = 0x811C9DC5u;

    while (*s)
        h = (h ^ (unsigned char)*s++) * 0x01000193u;
    return h;
}

static void crumbs_seal(void)
{
    e1k_cr->hdr_sum = cr_hdr_sum(e1k_cr);
}

static void crumbs_init(void)
{
    static const char ver[] = E1K_VERSION_STR E1K_BUILD_STR;
    unsigned long sp = (unsigned long)e1k_log_area.crumbs_space;
    unsigned long start = (sp + 15) & ~15ul;
    volatile unsigned char *b;
    unsigned i, ebx = 0, edx = 0;
    unsigned long long t = e1k_rdtsc();

    /* within one page: if the block would cross a page boundary, it
     * starts at that boundary (the space holds two blocks) */
    if ((start & 0xFFFu) + sizeof(struct e1k_crumbs) > 0x1000u)
        start = (start + 0xFFFu) & ~0xFFFul;
    e1k_cr = (volatile struct e1k_crumbs *)start;
    b = (volatile unsigned char *)e1k_cr;
    for (i = 0; i < sizeof(struct e1k_crumbs); i++)
        b[i] = 0;

    cpuid1(&ebx, &edx);
    if (edx & (1u << 19))
        flush_line = ((ebx >> 8) & 0xFFu) * 8u;
    if (flush_line & (flush_line - 1))
        flush_line = 0;

    e1k_cr->layout = CR_LAYOUT;
    e1k_cr->size = sizeof(struct e1k_crumbs);
    e1k_cr->self_va = (cr_u32)start;
    e1k_cr->ring_va = (cr_u32)(unsigned long)&e1k_log_ring;
    e1k_cr->text_va = (cr_u32)(unsigned long)e1k_log_ring.text;
    e1k_cr->text_size = LOG_RING_SIZE;
    e1k_cr->boot_tsc_lo = (cr_u32)t;
    e1k_cr->boot_tsc_hi = (cr_u32)(t >> 32);
    e1k_cr->flush = flush_line != 0;
    e1k_cr->esp_min_main = 0xFFFFFFFFu;
    e1k_cr->esp_min_isr = 0xFFFFFFFFu;
    e1k_cr->tmr_min_us = 0xFFFFFFFFu;
    for (i = 0; i < 16 && ver[i]; i++)
        ((volatile unsigned char *)e1k_cr->version)[i] = (unsigned char)ver[i];
    cr_pieces_init(e1k_cr, e1k_cr->text_va, (const unsigned char *)e1k_log_ring.text);
    e1k_cr->log_head = (cr_u32)e1k_log_ring.head;
    /* the signature last, as plain stores of four constants */
    e1k_cr->sig[3] = build_id(ver);
    e1k_cr->sig[2] = CR_SIG2;
    e1k_cr->sig[1] = CR_SIG1;
    e1k_cr->sig[0] = CR_SIG0;
    crumbs_seal();
    crumbs_flush_all();
}

void crumbs_set_tsc_per_us(unsigned tsc_per_us)
{
    e1k_cr->tsc_per_us = tsc_per_us;
    crumbs_seal();
    crumbs_flush_all();
}

void crumbs_set_boot(unsigned boot_seq)
{
    e1k_cr->boot_seq = boot_seq;
    crumbs_seal();
    crumbs_flush_all();
}

void log_init(void)
{
    static const char sig[8] = "E1KLOG";
    unsigned i;

    for (i = 0; i < sizeof sig; i++)
        e1k_log_ring.sig[i] = sig[i];
    crumbs_init();
    /* QEMU's debugcon answers reads of its port with 0xE9 (its readback
     * property). On a PC the port is unassigned: a read goes to the LPC
     * bus, nothing claims it and it returns 0xFF, and nothing is ever
     * written there. Two reads, so a floating bus that happens to show
     * 0xE9 once does not turn the port on. */
    log_e9 = e1k_inb(0xE9) == 0xE9 && e1k_inb(0xE9) == 0xE9;
}

void log_line(char level, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    log_vline(level, fmt, ap);
    va_end(ap);
}

void log_vline(char level, const char *fmt, va_list ap)
{
    char line[160];
    int n, i;
    unsigned start = (unsigned)(e1k_log_ring.head % LOG_RING_SIZE), t;
    volatile char *text = e1k_log_ring.text;

    line[0] = 'e'; line[1] = '1'; line[2] = 'k'; line[3] = ' ';
    line[4] = '['; line[5] = level; line[6] = ']'; line[7] = ' ';
    n = 8 + fmt_vsnprintf(line + 8, sizeof line - 9, fmt, ap);
    line[n++] = '\n';
    bc_stack_sample();

    /* each byte with the fingerprint of its page (crumbs.h) */
    for (i = 0; i < n; i++) {
        t = (start + (unsigned)i) % LOG_RING_SIZE;
        cr_text_store(e1k_cr, t, (unsigned char)text[t], (unsigned char)line[i]);
        text[t] = line[i];
    }
    e1k_log_ring.head += (unsigned)n;
    e1k_cr->log_head = (cr_u32)e1k_log_ring.head;
    e1k_cr->log_lines++;
    if (flush_line) {
        unsigned first = (unsigned)n;
        if (start + first > LOG_RING_SIZE)
            first = LOG_RING_SIZE - start;
        flush_range(text + start, first);
        if (first < (unsigned)n)
            flush_range(text, (unsigned)n - first);
        flush_range(&e1k_log_ring.head, sizeof e1k_log_ring.head);
        /* the fingerprints of the pieces written to, and the head */
        flush_range(e1k_cr->piece, sizeof e1k_cr->piece);
        flush_range(&e1k_cr->log_head, 2 * sizeof(cr_u32));
    }

    if (log_e9)
        for (i = 0; i < n; i++)
            e1k_outb(0xE9, (unsigned char)line[i]);
}
