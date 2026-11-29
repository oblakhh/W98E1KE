/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * delay.h - microsecond busy-waits without the HAL (ndis/design.md
 * "Delays"). NdisStallExecution is the NT DDK's macro for the kernel's
 * KeStallExecutionProcessor, which Windows 98 SE's NDIS.SYS does not
 * export; the driver counts time stamp counter ticks instead, calibrated
 * once against PIT channel 2.
 */
#ifndef E1K_DELAY_H
#define E1K_DELAY_H

/* Calibrate; called once from DriverEntry, takes about 5 ms. Until it has
 * run, and if calibration fails, delays assume a 4 GHz TSC, which only
 * makes them longer. */
void delay_init(void);

/* Busy-wait at least us microseconds (up to about one second). */
void delay_us(unsigned us);

/* TSC ticks per microsecond as calibrated, for the log. */
unsigned delay_tsc_per_us(void);

#endif
