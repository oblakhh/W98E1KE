/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * crt.c - the few C library functions GCC may call on its own (structure
 * copies and clears), without the CRT (design direction 2). rep movsb and
 * rep stosb: fast on the target CPUs ("enhanced rep movsb", Ivy Bridge),
 * and they touch no FPU or SSE state.
 */
void *memcpy(void *dst, const void *src, unsigned n);
void *memset(void *dst, int c, unsigned n);
void *memmove(void *dst, const void *src, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);

void *memcpy(void *dst, const void *src, unsigned n)
{
    void *d = dst;
    __asm__ __volatile__("rep movsb"
                         : "+D"(d), "+S"(src), "+c"(n)
                         :
                         : "memory");
    return dst;
}

void *memset(void *dst, int c, unsigned n)
{
    void *d = dst;
    __asm__ __volatile__("rep stosb"
                         : "+D"(d), "+c"(n)
                         : "a"(c)
                         : "memory");
    return dst;
}

void *memmove(void *dst, const void *src, unsigned n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d <= s || d >= s + n)
        return memcpy(dst, src, n);
    while (n--)
        d[n] = s[n];
    return dst;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}
