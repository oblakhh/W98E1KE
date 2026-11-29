/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * pciscan.c - PCISCAN.EXE, a read-only dump of PCI configuration space and of
 * Windows 98's resource allocations, to look for a device that answers at an
 * address no BAR claims (docs/windows98-ndis.md "Resources",
 * tools/README.md "PCISCAN.EXE, DPMIMAP.EXE, PEEK.EXE"). A Win32 console
 * program without a C runtime: entry start(), imports from KERNEL32.DLL and
 * ADVAPI32.DLL only, audited against Windows 98 SE's exports
 * (tools/gen/check_win32.py).
 *
 *   PCISCAN [/o FILE]
 *
 * Output (standard output, or FILE with /o; CR LF):
 *   cfg BB:DD.F OOO: 4 dwords   every function of every bus through
 *                     configuration mechanism #1: 256 bytes of Intel's
 *                     functions on bus 0 (the chipset), the 64-byte header of
 *                     the others
 *   bar BB:DD.F N mem|io ADDR   each BAR's base as the BIOS or Windows set it
 *                     (no size: sizing a BAR means writing it)
 *   dyn KEY key=... status=... problem=...   every devnode under
 *                     HKEY_DYN_DATA\Config Manager\Enum, with its Allocation
 *                     (the resources Windows gave it) in hex
 *
 * What it writes: nothing to any device. Configuration space is read
 * through ports CF8h/CFCh: the address register CF8h is written (that is how
 * mechanism #1 selects a register) and put back to the value it had after
 * each read; the data port CFCh is only read. Each register is read twice
 * until two reads agree, since Windows' own configuration accesses may come
 * between the address and the data. The registry is opened read-only.
 * Exit code: 0 ok, 2 usage, 3 the file could not be opened.
 */
#include <windows.h>

typedef unsigned int u32;
typedef unsigned char u8;

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

static HANDLE out;
static char buf[1024];
static u32 bl;

static void put(const char *s) { while (*s && bl < sizeof buf - 3) buf[bl++] = *s++; }
static void putx(u32 v, int digits)
{
    int i;
    for (i = (digits - 1) * 4; i >= 0; i -= 4)
        if (bl < sizeof buf - 3) buf[bl++] = "0123456789abcdef"[(v >> i) & 15];
}
static void nl(void)
{
    DWORD w;
    buf[bl++] = '\r';
    buf[bl++] = '\n';
    WriteFile(out, buf, bl, &w, NULL);
    bl = 0;
}

static __inline__ void outl(unsigned short p, u32 v) { __asm__ __volatile__("outl %0, %w1" : : "a"(v), "Nd"(p)); }
static __inline__ u32 inl(unsigned short p) { u32 v; __asm__ __volatile__("inl %w1, %0" : "=a"(v) : "Nd"(p)); return v; }

static u32 cfg(u32 b, u32 d, u32 f, u32 r)
{
    u32 a = 0x80000000u | (b << 16) | (d << 11) | (f << 8) | (r & 0xfc), v1 = 0, v2, old;
    int tries;
    old = inl(0xcf8);
    for (tries = 0; tries < 4; tries++) {
        outl(0xcf8, a);
        v1 = inl(0xcfc);
        outl(0xcf8, a);
        v2 = inl(0xcfc);
        if (v1 == v2)
            break;
    }
    outl(0xcf8, old);
    return v1;
}

static void dump_dev(u32 b, u32 d, u32 f, u32 n)
{
    u32 r;
    for (r = 0; r < n; r += 16) {
        u32 i;
        put("cfg ");
        putx(b, 2); put(":"); putx(d, 2); put("."); putx(f, 1);
        put(" "); putx(r, 3); put(":");
        for (i = 0; i < 16; i += 4) { put(" "); putx(cfg(b, d, f, r + i), 8); }
        nl();
    }
}

/* the BARs of a type 0 header (6) or a bridge (2), their bases only */
static void bars(u32 b, u32 d, u32 f, u32 hdr)
{
    u32 i, n = (hdr & 0x7f) == 1 ? 2 : (hdr & 0x7f) == 0 ? 6 : 0;
    for (i = 0; i < n; i++) {
        u32 v = cfg(b, d, f, 0x10 + 4 * i), hi = 0;
        int mem64 = !(v & 1) && ((v >> 1) & 3) == 2;
        if (mem64 && i + 1 < n)
            hi = cfg(b, d, f, 0x10 + 4 * (i + 1));
        if (v & ~0xfu) {
            put("bar "); putx(b, 2); put(":"); putx(d, 2); put("."); putx(f, 1);
            put(" "); putx(i, 1);
            if (v & 1) { put(" io  "); putx(v & ~3u, 8); }
            else {
                put(" mem ");
                if (hi) { putx(hi, 8); put(":"); }
                putx(v & ~0xfu, 8);
                put(mem64 ? " 64-bit" : "");
                put((v & 8) ? " prefetchable" : "");
            }
            nl();
        }
        if (mem64) i++;
    }
}

static void scan_pci(void)
{
    u32 b, d, f;
    for (b = 0; b < 256; b++)
        for (d = 0; d < 32; d++)
            for (f = 0; f < 8; f++) {
                u32 id = cfg(b, d, f, 0), hdr;
                if (id == 0xffffffffu || id == 0 || (id & 0xffff) == 0xffff) {
                    if (f == 0) break;
                    continue;
                }
                hdr = (cfg(b, d, f, 0x0c) >> 16) & 0xff;
                dump_dev(b, d, f, (b == 0 && (id & 0xffff) == 0x8086) ? 256 : 64);
                bars(b, d, f, hdr);
                if (f == 0 && !(hdr & 0x80)) break;
            }
}

static void hexval(const u8 *p, DWORD n)
{
    DWORD i;
    for (i = 0; i < n; i++) {
        if (i % 32 == 0) { if (i) nl(); put("  hex"); }
        put(" "); putx(p[i], 2);
    }
    nl();
}

static void scan_dyn(void)
{
    HKEY e;
    DWORD i;
    static char name[256];
    static u8 val[4096];
    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &e) != ERROR_SUCCESS) {
        put("dyn: cannot open HKEY_DYN_DATA\\Config Manager\\Enum"); nl();
        return;
    }
    for (i = 0; RegEnumKeyA(e, i, name, sizeof name) == ERROR_SUCCESS; i++) {
        HKEY k;
        DWORD type, len;
        if (RegOpenKeyExA(e, name, 0, KEY_READ, &k) != ERROR_SUCCESS)
            continue;
        put("dyn "); put(name);
        len = sizeof val - 1;
        if (RegQueryValueExA(k, "HardWareKey", NULL, &type, val, &len) == ERROR_SUCCESS) {
            val[len] = 0; put(" key="); put((char *)val);
        }
        len = 4;
        if (RegQueryValueExA(k, "Status", NULL, &type, val, &len) == ERROR_SUCCESS) {
            put(" status="); putx(*(u32 *)val, 8);
        }
        len = 4;
        if (RegQueryValueExA(k, "Problem", NULL, &type, val, &len) == ERROR_SUCCESS) {
            put(" problem="); putx(*(u32 *)val, 8);
        }
        nl();
        len = sizeof val;
        if (RegQueryValueExA(k, "Allocation", NULL, &type, val, &len) == ERROR_SUCCESS && len) {
            put(" allocation "); putx(len, 4); nl();
            hexval(val, len);
        }
        RegCloseKey(k);
    }
    RegCloseKey(e);
}

void __stdcall start(void)
{
    const char *p = GetCommandLineA();
    static char path[MAX_PATH];
    u32 i = 0;
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    if ((p[0] == '/' || p[0] == '-') && (p[1] | 32) == 'o' && p[2] == ' ') {
        p += 3;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && i < sizeof path - 1) path[i++] = *p++;
        path[i] = 0;
        while (*p == ' ') p++;
        if (!i) ExitProcess(2);
    }
    if (*p) {
        static const char u[] = "usage: PCISCAN [/o FILE]\r\n";
        DWORD w;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), u, sizeof u - 1, &w, NULL);
        ExitProcess(2);
    }
    if (i)
        out = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    else
        out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE) ExitProcess(3);
    put("pciscan 2"); nl();
    scan_pci();
    scan_dyn();
    put("end"); nl();
    if (i) CloseHandle(out);
    ExitProcess(0);
}
