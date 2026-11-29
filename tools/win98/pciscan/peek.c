/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * peek.c - PEEK.EXE, 32-bit reads of linear addresses, for a look at what
 * answers behind a physical range that DPMIMAP.EXE found mapped
 * (tools/README.md "PCISCAN.EXE, DPMIMAP.EXE, PEEK.EXE", docs/windows98-ndis.md
 * "Resources"). A Win32 console program without a C runtime: entry start(),
 * imports from KERNEL32.DLL only, audited against Windows 98 SE's exports
 * (tools/gen/check_win32.py).
 *
 *   PEEK [/o FILE] ADDR[,COUNT]...
 *
 * ADDR is a linear address in hex (4-byte aligned), COUNT a number of dwords
 * (decimal, default 1, at most 1024). Each dword is one aligned 32-bit read,
 * after IsBadReadPtr says the address is mapped; one line per dword,
 * "peek ADDR = VALUE" or "peek ADDR not readable", to standard output or
 * FILE (CR LF). On Windows 98 the system arena (80000000-BFFFFFFF), where
 * VMM maps device memory, is readable from a Win32 program.
 *
 * What it writes: nothing but its output. A read of a device's register can
 * have an effect of its own (some registers clear when read, such as the
 * 82579's and 82574L's ICR at offset 00C0h and their statistics counters at
 * 4000h-40FFh): peek at a range that no driver owns, or at registers known to
 * be plain. Exit code: 0 ok, 2 usage, 3 the file could not be opened.
 */
#include <windows.h>

typedef unsigned int u32;

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

static HANDLE out;
static char buf[256];
static u32 bl;

static void put(const char *s) { while (*s && bl < sizeof buf - 3) buf[bl++] = *s++; }
static void putx(u32 v) { int i; for (i = 28; i >= 0; i -= 4) buf[bl++] = "0123456789abcdef"[(v >> i) & 15]; }
static void nl(void) { DWORD w; buf[bl++] = '\r'; buf[bl++] = '\n'; WriteFile(out, buf, bl, &w, NULL); bl = 0; }

static void usage(void)
{
    static const char u[] = "usage: PEEK [/o FILE] ADDR[,COUNT]...  (ADDR hex, COUNT dwords)\r\n";
    DWORD w;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), u, sizeof u - 1, &w, NULL);
    ExitProcess(2);
}

void __stdcall start(void)
{
    const char *p = GetCommandLineA(), *q;
    static char path[MAX_PATH];
    u32 i = 0;
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; } else while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    if ((p[0] == '/' || p[0] == '-') && (p[1] | 32) == 'o' && p[2] == ' ') {
        p += 3;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && i < sizeof path - 1) path[i++] = *p++;
        path[i] = 0;
        if (!i) usage();
    }
    /* check every argument before the first read */
    for (q = p; ; ) {
        u32 n = 0, c = 0;
        while (*q == ' ') q++;
        if (!*q) break;
        for (; *q && *q != ' ' && *q != ','; q++, n++) {
            char ch = (char)(*q | 32);
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) usage();
        }
        if (!n || n > 8) usage();
        if (*q == ',') {
            for (q++; *q >= '0' && *q <= '9'; q++) c = c * 10 + (u32)(*q - '0');
            if (!c || c > 1024) usage();
        }
        if (*q && *q != ' ') usage();
    }
    if (q == p) usage();
    if (i)
        out = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    else
        out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE) ExitProcess(3);
    for (;;) {
        u32 a = 0, c = 1, k;
        while (*p == ' ') p++;
        if (!*p) break;
        while (*p && *p != ' ' && *p != ',') {
            char ch = (char)(*p++ | 32);
            a = a * 16 + (u32)(ch <= '9' ? ch - '0' : ch - 'a' + 10);
        }
        if (*p == ',') {
            c = 0;
            for (p++; *p >= '0' && *p <= '9'; p++) c = c * 10 + (u32)(*p - '0');
        }
        a &= ~3u;
        for (k = 0; k < c; k++, a += 4) {
            put("peek "); putx(a);
            if (IsBadReadPtr((const void *)a, 4)) put(" not readable");
            else { put(" = "); putx(*(volatile u32 *)a); }
            nl();
        }
    }
    if (i) CloseHandle(out);
    ExitProcess(0);
}
