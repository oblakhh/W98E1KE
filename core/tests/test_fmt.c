/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* test_fmt.c - core/fmt.c against the host's snprintf (make test) */
#include <stdio.h>
#include <string.h>
#include "fmt.h"

static int failures, checks;

#define CHECK(size, ...)                                                   \
    do {                                                                   \
        char a[64], b[64];                                                 \
        int ra = fmt_snprintf(a, size, __VA_ARGS__);                       \
        int rb = snprintf(b, size, __VA_ARGS__);                           \
        if (rb >= (int)(size))                                             \
            rb = (size) ? (int)(size) - 1 : 0;                             \
        checks++;                                                          \
        if (strcmp(a, b) || ra != rb) {                                    \
            failures++;                                                    \
            printf("FAIL line %d: \"%s\" (%d) vs \"%s\" (%d)\n", __LINE__, \
                   a, ra, b, rb);                                          \
        }                                                                  \
    } while (0)

int main(void)
{
    CHECK(64, "plain");
    CHECK(64, "%d %d %d", 0, -1, 2147483647);
    CHECK(64, "%d", (int)0x80000000);
    CHECK(64, "%u %x %X", 4294967295u, 0xdeadbeefu, 0xdeadbeefu);
    CHECK(64, "%08x|%8x|%-8x|", 0x1234u, 0x1234u, 0x1234u);
    CHECK(64, "%5d|%-5d|%05d", -42, -42, -42);
    CHECK(64, "%s|%10s|%-10s|", "abc", "abc", "abc");
    CHECK(64, "%c%c%%", 'o', 'k');
    CHECK(64, "%lu %lx", 7ul, 0xfful);
    CHECK(8, "truncated %d", 123456);
    CHECK(1, "x");
    printf("test_fmt: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
