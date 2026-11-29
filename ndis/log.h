/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * log.h - the driver's log (ndis/design.md "Log"): every line goes into a
 * ring buffer in the driver's image, and to QEMU's debug console (port
 * 0xE9) when that port reads back 0xE9. Lines carry a level letter:
 * E error, W warning, I information, D detail. Beside the ring, in the
 * same static block, the breadcrumbs (crumbs.h, bc.h).
 */
#ifndef E1K_LOG_H
#define E1K_LOG_H

#include "crumbs.h"

#define LOG_RING_SIZE 65536u

void log_init(void);
#include <stdarg.h>

void log_line(char level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void log_vline(char level, const char *fmt, va_list ap);

#define LOGE(...) log_line('E', __VA_ARGS__)
#define LOGW(...) log_line('W', __VA_ARGS__)
#define LOGI(...) log_line('I', __VA_ARGS__)
#define LOGD(...) log_line('D', __VA_ARGS__)

/* the ring, for a debugger or the dump tool E1KLOG.EXE (ndis/design.md
 * "Log"): a signature, the running byte count, the text's size, then
 * LOG_RING_SIZE bytes of text, oldest overwritten first. The layout is
 * the dump tool's contract (tools/win98/e1klog/e1klog.c). */
struct log_ring {
    char sig[8];              /* "E1KLOG\0\0" */
    unsigned long head;       /* total bytes written; offset = head % size */
    unsigned long size;       /* LOG_RING_SIZE */
    char text[LOG_RING_SIZE];
};

/* The breadcrumbs follow the ring in the same static block: the block is
 * placed in crumbs_space at run time so that it lies within one page
 * (one physical page, for E1KPM.EXE), 16-byte aligned. */
#define LOG_CRUMBS_SPACE 2048u
_Static_assert(sizeof(struct e1k_crumbs) <= LOG_CRUMBS_SPACE, "the breadcrumbs fit");
_Static_assert(CR_TEXT_SIZE == LOG_RING_SIZE, "the breadcrumbs know the ring's size");

struct log_area {
    struct log_ring ring;
    unsigned char crumbs_space[2 * LOG_CRUMBS_SPACE + 16];
};
extern struct log_area e1k_log_area;
#define e1k_log_ring (e1k_log_area.ring)

/* the breadcrumbs as placed by log_init */
extern volatile struct e1k_crumbs *e1k_cr;

/* the header's fields known after log_init: delay_init's calibration and
 * MiniportInitialize's boot number */
void crumbs_set_tsc_per_us(unsigned tsc_per_us);
void crumbs_set_boot(unsigned boot_seq);

/* Write the cache lines of the block (or of its first, hot part) back to
 * memory with clflush, when the CPU has it: a reset discards the caches,
 * and what was only there would be lost to E1KPM.EXE. */
void crumbs_flush_where(void);   /* the places and their time stamps */
void crumbs_flush_hot(void);     /* those and the counters, snapshots */
void crumbs_flush_all(void);

#endif
