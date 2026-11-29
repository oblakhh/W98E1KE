/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * delay.c - see delay.h. Calibration: PIT channel 2 counts down a known
 * number of its 1.193182 MHz clocks in mode 0 (OUT2 rises at terminal
 * count, read back in port 0x61 bit 5) while the TSC is read before and
 * after. Interrupts during the measurement can only make the count of
 * TSC ticks larger, so every error makes delays longer, never shorter.
 * The speaker stays off (port 0x61 bit 1 cleared); bits 0 and 1 of port
 * 0x61 are restored afterwards.
 */
#include "bc.h"
#include "delay.h"
#include "io.h"
#include "log.h"

#define PIT_HZ          1193182u
#define PIT_CH2         0x42
#define PIT_MODE        0x43
#define PORT_B          0x61
#define PORT_B_GATE2    0x01
#define PORT_B_SPEAKER  0x02
#define PORT_B_OUT2     0x20

#define CAL_US          5000u                      /* measurement window */
#define CAL_COUNT       (PIT_HZ / (1000000u / CAL_US)) /* 5965 clocks */
#define FALLBACK_TICKS  4000u                      /* a 4 GHz TSC */
#define CAL_TIMEOUT     400000000ull               /* TSC ticks, >= 100 ms */

static unsigned tsc_per_us = FALLBACK_TICKS;

void delay_init(void)
{
    unsigned char portb = e1k_inb(PORT_B);
    unsigned long long t0, t1, now;
    unsigned ticks, us;
    int timed_out = 0;

    /* gate 2 on, speaker off; channel 2, LSB then MSB, mode 0, binary */
    e1k_outb(PORT_B, (unsigned char)((portb & ~PORT_B_SPEAKER) | PORT_B_GATE2));
    e1k_outb(PIT_MODE, 0xB0);
    e1k_outb(PIT_CH2, (unsigned char)(CAL_COUNT & 0xFF));
    t0 = e1k_rdtsc();
    e1k_outb(PIT_CH2, (unsigned char)(CAL_COUNT >> 8)); /* counting starts */
    for (;;) {
        now = e1k_rdtsc();
        if (e1k_inb(PORT_B) & PORT_B_OUT2)
            break;
        if (now - t0 > CAL_TIMEOUT) {
            timed_out = 1;
            break;
        }
    }
    t1 = e1k_rdtsc();
    e1k_outb(PORT_B, portb);

    /* the count takes CAL_COUNT + 1 clocks */
    us = (unsigned)(((unsigned long long)(CAL_COUNT + 1) * 1000000u + PIT_HZ - 1) / PIT_HZ);
    ticks = (unsigned)(t1 - t0);
    if (timed_out) {
        LOGW("delay: PIT channel 2 did not count (port 0x61 %02x after %u TSC ticks), "
             "assuming %u ticks/us", e1k_inb(PORT_B), ticks, FALLBACK_TICKS);
        return;
    }
    if (ticks / us < 100 || ticks / us > 10000) {
        LOGW("delay: %u TSC ticks in %u us is implausible, assuming %u ticks/us",
             ticks, us, FALLBACK_TICKS);
        return;
    }
    tsc_per_us = (ticks + us - 1) / us;
    crumbs_set_tsc_per_us(tsc_per_us);
    LOGI("delay: %u TSC ticks in %u us, %u ticks/us", ticks, us, tsc_per_us);
}

/* the wait in progress is in the breadcrumbs (delay_us 0: none) */
void delay_us(unsigned us)
{
    unsigned long long start = e1k_rdtsc();
    unsigned long long n = (unsigned long long)us * tsc_per_us;

    e1k_cr->delay_tsc_lo = (cr_u32)start;
    e1k_cr->delay_tsc_hi = (cr_u32)(start >> 32);
    e1k_cr->delay_us = us ? us : 1;
    bc_stack_sample();
    while (e1k_rdtsc() - start < n)
        e1k_cpu_pause();
    e1k_cr->delay_us = 0;
}

unsigned delay_tsc_per_us(void)
{
    return tsc_per_us;
}
