/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * fmt.h - a small vsnprintf for the driver's log (no CRT in the driver,
 * design direction 2). Conversions: %d %i %u %x %X %p %s %c %%, with
 * flags '0' and '-', a field width, and the length modifier 'l' (ignored:
 * int and long are both 32 bits here). The output is always terminated
 * when size > 0; the return value is the number of characters written,
 * without the terminator.
 */
#ifndef E1K_FMT_H
#define E1K_FMT_H

#include <stdarg.h>

int fmt_vsnprintf(char *buf, unsigned size, const char *fmt, va_list ap);
int fmt_snprintf(char *buf, unsigned size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif
