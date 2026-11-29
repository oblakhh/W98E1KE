/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* check.h - the host tests' checks: each failure prints its line, the
 * test ends with one summary line and exits non-zero on a failure. */
#ifndef E1K_CHECK_H
#define E1K_CHECK_H

#include <stdio.h>

static int check_failures = 0, check_count = 0;

#define CHECK(cond)                                                             \
    do {                                                                        \
        check_count++;                                                          \
        if (!(cond)) {                                                          \
            check_failures++;                                                   \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                       \
    } while (0)

#define CHECK_EQ(a, b)                                                          \
    do {                                                                        \
        unsigned long long va_ = (unsigned long long)(a);                       \
        unsigned long long vb_ = (unsigned long long)(b);                       \
        check_count++;                                                          \
        if (va_ != vb_) {                                                       \
            check_failures++;                                                   \
            printf("FAIL %s:%d: %s == %#llx, want %s == %#llx\n", __FILE__,     \
                   __LINE__, #a, va_, #b, vb_);                                 \
        }                                                                       \
    } while (0)

static int check_done(const char *name)
{
    printf("%s: %d checks, %d failures\n", name, check_count, check_failures);
    return check_failures != 0;
}

#endif
