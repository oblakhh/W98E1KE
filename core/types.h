/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* types.h - fixed-size integer types for core/, without the C library
 * (ILP32 in the driver, LP64 or ILP32 on the host). */
#ifndef E1K_TYPES_H
#define E1K_TYPES_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

_Static_assert(sizeof(u16) == 2 && sizeof(u32) == 4 && sizeof(u64) == 8, "integer sizes");

#endif
