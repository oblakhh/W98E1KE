/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * dpmimap.c - DPMIMAP.EXE, the linear address of a physical range, for
 * PEEK.EXE (tools/README.md "PCISCAN.EXE, DPMIMAP.EXE, PEEK.EXE",
 * docs/windows98-ndis.md "Resources"). A Win16 program (Open Watcom,
 * wcl -bt=windows -bcl=windows), because DPMI is a service for 16-bit
 * protected-mode programs: function 0800h (physical address mapping) returns
 * the linear address through which VMM maps a physical range. VMM hands out
 * a mapping it already has for that range (as it does for a driver's
 * NdisMMapIoSpace), or makes a new one; the mapping stays for the rest of
 * the session. No window, no message loop.
 *
 *   DPMIMAP [/o FILE] PHYS[,SIZE]...
 *
 * PHYS and SIZE in hex (SIZE default 1000, one page). For each range one line
 * "phys PHYS size SIZE -> linear LINEAR" (ffffffff when DPMI refused) in
 * FILE, default C:\DPMIMAP.TXT (a Win16 program has no standard output).
 *
 * What it writes: nothing to any device and nothing to memory but its file;
 * VMM's page tables get the mapping. Exit code: 0 ok, 1 the file could not
 * be made, 2 usage.
 */
#include <windows.h>

/* in: BX:CX physical address, SI:DI size; out: BX:CX linear (ffffffff on carry) */
unsigned long dpmi_0800(unsigned short bx, unsigned short cx, unsigned short si, unsigned short di);
#pragma aux dpmi_0800 = \
    "mov ax, 0800h" \
    "int 31h" \
    "jc fail" \
    "mov dx, bx" \
    "mov ax, cx" \
    "jmp done" \
    "fail: mov dx, 0ffffh" \
    "mov ax, 0ffffh" \
    "done:" \
    parm [bx] [cx] [si] [di] \
    value [dx ax] modify [bx cx si di];

static char line[128];
static char path[128] = "C:\\DPMIMAP.TXT";

static int hexdig(char c)
{
    c = (char)(c | 32);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* a hex number at *pp, at most 8 digits; -1 on none */
static int hexnum(LPSTR *pp, unsigned long *v)
{
    LPSTR p = *pp;
    int n = 0, d;
    *v = 0;
    while ((d = hexdig(*p)) >= 0 && n < 8) { *v = (*v << 4) | (unsigned long)d; p++; n++; }
    if (!n || hexdig(*p) >= 0) return -1;
    *pp = p;
    return 0;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    HFILE f;
    LPSTR p = cmd;
    int i;
    (void)hi; (void)hp; (void)show;
    while (*p == ' ') p++;
    if ((p[0] == '/' || p[0] == '-') && (p[1] | 32) == 'o' && p[2] == ' ') {
        p += 3;
        while (*p == ' ') p++;
        for (i = 0; *p && *p != ' ' && i < (int)sizeof path - 1; i++) path[i] = *p++;
        path[i] = 0;
        if (!i) return 2;
    }
    {   /* every argument checked before the first mapping */
        LPSTR q = p;
        unsigned long v;
        int n = 0;
        for (;;) {
            while (*q == ' ') q++;
            if (!*q) break;
            if (hexnum(&q, &v)) return 2;
            if (*q == ',') { q++; if (hexnum(&q, &v) || !v) return 2; }
            if (*q && *q != ' ') return 2;
            n++;
        }
        if (!n) return 2;
    }
    f = _lcreat(path, 0);
    if (f == HFILE_ERROR) return 1;
    for (;;) {
        unsigned long ph, sz = 0x1000UL, l;
        while (*p == ' ') p++;
        if (!*p) break;
        hexnum(&p, &ph);
        if (*p == ',') { p++; hexnum(&p, &sz); }
        l = dpmi_0800((unsigned short)(ph >> 16), (unsigned short)ph, (unsigned short)(sz >> 16),
                      (unsigned short)sz);
        wsprintf(line, "phys %08lx size %08lx -> linear %08lx\r\n", ph, sz, l);
        _lwrite(f, line, lstrlen(line));
    }
    _lclose(f);
    return 0;
}
