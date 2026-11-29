/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* fmt.c - see fmt.h */
#include "fmt.h"

struct out {
    char *buf;
    unsigned size;
    unsigned n;
};

static void put(struct out *o, char c)
{
    if (o->n + 1 < o->size)
        o->buf[o->n] = c;
    o->n++;
}

static void put_padded(struct out *o, const char *s, unsigned len,
                       unsigned width, int left, char pad)
{
    unsigned i;
    if (!left)
        for (i = len; i < width; i++)
            put(o, pad);
    for (i = 0; i < len; i++)
        put(o, s[i]);
    if (left)
        for (i = len; i < width; i++)
            put(o, ' ');
}

int fmt_vsnprintf(char *buf, unsigned size, const char *fmt, va_list ap)
{
    struct out o;
    o.buf = buf;
    o.size = size;
    o.n = 0;

    while (*fmt) {
        char tmp[12];
        const char *s;
        unsigned len, width = 0, v, base;
        int left = 0, neg = 0, upper = 0;
        char pad = ' ';

        if (*fmt != '%') {
            put(&o, *fmt++);
            continue;
        }
        fmt++;
        for (;; fmt++) {
            if (*fmt == '0')
                pad = '0';
            else if (*fmt == '-')
                left = 1;
            else
                break;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (unsigned)(*fmt++ - '0');
        while (*fmt == 'l')
            fmt++;
        if (left)
            pad = ' ';

        switch (*fmt) {
        case 's':
            s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            for (len = 0; s[len]; len++)
                ;
            put_padded(&o, s, len, width, left, ' ');
            break;
        case 'c':
            tmp[0] = (char)va_arg(ap, int);
            put_padded(&o, tmp, 1, width, left, ' ');
            break;
        case 'd':
        case 'i':
        case 'u':
        case 'x':
        case 'X':
        case 'p':
            if (*fmt == 'd' || *fmt == 'i') {
                int sv = va_arg(ap, int);
                neg = sv < 0;
                v = neg ? 0u - (unsigned)sv : (unsigned)sv;
                base = 10;
            } else if (*fmt == 'u') {
                v = va_arg(ap, unsigned);
                base = 10;
            } else if (*fmt == 'p') {
                v = (unsigned)(unsigned long)va_arg(ap, void *);
                base = 16;
                if (!width) {
                    width = 8;
                    pad = '0';
                }
            } else {
                v = va_arg(ap, unsigned);
                base = 16;
                upper = *fmt == 'X';
            }
            len = 0;
            do {
                unsigned d = v % base;
                tmp[sizeof tmp - 1 - len++] =
                    (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
                v /= base;
            } while (v);
            if (neg) {
                if (pad == '0') {
                    put(&o, '-');
                    if (width)
                        width--;
                } else {
                    tmp[sizeof tmp - 1 - len++] = '-';
                }
            }
            put_padded(&o, tmp + sizeof tmp - len, len, width, left, pad);
            break;
        case '%':
            put(&o, '%');
            break;
        case 0:
            fmt--; /* a lone '%' at the end */
            break;
        default:
            put(&o, '%');
            put(&o, *fmt);
            break;
        }
        fmt++;
    }
    if (size)
        buf[o.n < size ? o.n : size - 1] = 0;
    return (int)(o.n < size ? o.n : (size ? size - 1 : 0));
}

int fmt_snprintf(char *buf, unsigned size, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = fmt_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
