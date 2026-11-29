/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * e1klog.exe - dumps the driver's log ring (ndis/design.md "Log",
 * tools/README.md). A Win32 console program without a C runtime: entry
 * start(), imports from KERNEL32.DLL and ADVAPI32.DLL only, audited against
 * Windows 98 SE's exports (tools/gen/check_win32.py).
 *
 *   E1KLOG [/o FILE] [/a] [/c] [/follow [SECS]] [/addr HEX]
 *
 *   /o FILE        write the log to FILE (created, or appended with /a)
 *                  instead of standard output
 *   /c             after the log, the breadcrumbs (ndis/crumbs.h) decoded,
 *                  lines starting "crumbs: "
 *   /follow [SECS] after the dump, keep writing new lines as the driver logs
 *                  them, for SECS seconds (without SECS until killed)
 *   /addr HEX      the ring's linear address, instead of the registry's
 *
 * How it finds the ring: W98E1KE.SYS writes the linear address of its ring
 * (struct log_ring, ndis/log.h) as the value LogRing into its driver key,
 * HKLM\System\CurrentControlSet\Services\Class\Net\NNNN, at every
 * MiniportInitialize. The tool takes the first such value under Class\Net
 * whose address holds a valid ring: readable (IsBadReadPtr), signature
 * "E1KLOG", size 65536. On Windows 98 the system arena, where NDIS loads the
 * driver, is readable from a Win32 program. A value from an earlier boot
 * that points at nothing valid is reported and skipped.
 *
 * Output: the ring's lines in order, CR LF line ends; status lines
 * "e1klog: ..." on standard output (with /o they are all it has, and RCAGENT's
 * run --capture sees standard output only).
 * Exit code: 0 ok, 1 no ring found (or it went away), 2 usage, 3 file error.
 */
#include <windows.h>
#include "crumbs.h"

typedef unsigned long u32;

#define RING_SIZE 65536u
#define LINE_MAX_ 160u          /* the driver's longest line, ndis/log.c */
#define POLL_MS 250u

/* the driver's struct log_ring (ndis/log.h) */
struct ring_hdr {
    char sig[8];
    volatile u32 head;
    u32 size;
};

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--) *p++ = *q++;
    return d;
}

static HANDLE h_out, h_status;
static const char *o_file;
static int o_append, o_follow, have_addr, o_crumbs;
static u32 o_secs, o_addr;
static char snap[RING_SIZE];
static char obuf[2 * RING_SIZE + 64];

/* ---- output ---- */

static void wr(HANDLE h, const char *s, unsigned n)
{
    DWORD w;
    WriteFile(h, s, n, &w, NULL);
}

static char sline[512];
static unsigned sl;
static void sput(const char *s) { while (*s && sl < sizeof sline - 3) sline[sl++] = *s++; }
static void sputx(u32 v)
{
    int i;
    char c[2] = { 0, 0 };
    for (i = 28; i >= 0; i -= 4) {
        c[0] = "0123456789abcdef"[(v >> i) & 15];
        sput(c);
    }
}
static void sputu(u32 v)
{
    char t[12];
    int i = 0;
    do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (i && sl < sizeof sline - 3) sline[sl++] = t[--i];
}
static void sbegin(void) { sl = 0; sput("e1klog: "); }
static void semit(void)
{
    sline[sl++] = '\r';
    sline[sl++] = '\n';
    wr(h_status, sline, sl);
    sl = 0;
}

/* the ring's bytes [from, to) (running counts) as text, LF -> CR LF; NULs
 * (a ring not yet filled) are skipped */
static void emit_text(const char *text, u32 size, u32 from, u32 to)
{
    unsigned n = 0;

    while (from != to) {
        char c = text[from % size];
        from++;
        if (c == '\n')
            obuf[n++] = '\r';
        if (c)
            obuf[n++] = c;
        if (n >= sizeof obuf - 2) {
            wr(h_out, obuf, n);
            n = 0;
        }
    }
    if (n)
        wr(h_out, obuf, n);
}

/* ---- the breadcrumbs ---- */

static void wr(HANDLE h, const char *s, unsigned n);
static void cd_out(const char *line)
{
    unsigned n = 0;
    while (line[n])
        n++;
    wr(h_out, line, n);
    wr(h_out, "\r\n", 2);
}
#include "crumbdec.h"

static struct e1k_crumbs cr_copy;

/* the block follows the ring in the driver's static data, within
 * 2 * 2048 + 16 bytes (ndis/log.h struct log_area), 16-byte aligned, and
 * names its own address */
static int show_crumbs(const struct ring_hdr *r)
{
    u32 base = (u32)r + sizeof *r + RING_SIZE, a;
    const volatile cr_u32 *w;
    unsigned i;

    for (a = (base + 15) & ~15ul; a + sizeof cr_copy <= base + 2 * 2048 + 16; a += 16) {
        if (IsBadReadPtr((const void *)a, sizeof cr_copy))
            break;
        w = (const volatile cr_u32 *)a;
        if (w[0] != CR_SIG0 || w[1] != CR_SIG1 || w[2] != CR_SIG2 || w[4] != CR_LAYOUT ||
            w[6] != a)
            continue;
        for (i = 0; i < sizeof cr_copy / 4; i++)
            ((cr_u32 *)&cr_copy)[i] = w[i];
        cd_dump(&cr_copy);
        /* no second copy of the signature left behind in memory, where
         * E1KPM.EXE might find it after a hang */
        memset(&cr_copy, 0, sizeof cr_copy);
        return 1;
    }
    sbegin(); sput("no breadcrumbs of this layout after the ring (a driver of another build?)"); semit();
    return 0;
}

/* ---- finding the ring ---- */

static const struct ring_hdr *ring_check(u32 addr)
{
    const struct ring_hdr *r = (const struct ring_hdr *)addr;
    static const char sig[8] = "E1KLOG";
    int i;

    if (!addr || IsBadReadPtr(r, sizeof *r))
        return NULL;
    for (i = 0; i < 8; i++)
        if (r->sig[i] != sig[i])
            return NULL;
    if (r->size != RING_SIZE || IsBadReadPtr(r, sizeof *r + r->size))
        return NULL;
    return r;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* hex digits, optionally with 0x; returns 0 when there are none */
static int parse_hex(const char *s, u32 *out)
{
    u32 v = 0;
    int n = 0;

    while (*s == ' ')
        s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (; hexval(*s) >= 0 && n < 8; s++, n++)
        v = v << 4 | (u32)hexval(*s);
    *out = v;
    return n > 0;
}

static const char net_key[] = "System\\CurrentControlSet\\Services\\Class\\Net";
static char found_key[16];

/* LogRing of the driver keys: a REG_DWORD (what Windows 98 SE's
 * NdisWriteConfiguration makes of an NdisParameterHexInteger, ndis/design.md
 * "Log"), 4 bytes of REG_BINARY, or a string of hex digits */
static const struct ring_hdr *ring_from_registry(int report)
{
    HKEY net, k;
    DWORD i, type, len;
    char name[16];
    unsigned char val[32];
    const struct ring_hdr *r = NULL;

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, net_key, 0, KEY_READ, &net) != ERROR_SUCCESS) {
        if (report) { sbegin(); sput("HKLM\\"); sput(net_key); sput(" not found"); semit(); }
        return NULL;
    }
    for (i = 0; !r && RegEnumKeyA(net, i, name, sizeof name) == ERROR_SUCCESS; i++) {
        u32 addr = 0;
        int ok = 0;
        if (RegOpenKeyExA(net, name, 0, KEY_READ, &k) != ERROR_SUCCESS)
            continue;
        len = sizeof val - 1;
        if (RegQueryValueExA(k, "LogRing", NULL, &type, val, &len) == ERROR_SUCCESS) {
            if (type == REG_SZ) {
                val[len < sizeof val ? len : sizeof val - 1] = 0;
                ok = parse_hex((const char *)val, &addr);
            } else if ((type == REG_DWORD || type == REG_BINARY) && len == 4) {
                addr = val[0] | (u32)val[1] << 8 | (u32)val[2] << 16 | (u32)val[3] << 24;
                ok = 1;
            }
            if (ok)
                r = ring_check(addr);
            if (report && !r) {
                sbegin(); sput("Class\\Net\\"); sput(name); sput(" LogRing ");
                if (ok) { sputx(addr); sput(" holds no log ring (from an earlier boot?)"); }
                else { sput("of type "); sputu(type); sput(" not understood"); }
                semit();
            }
            if (r) {
                unsigned j;
                for (j = 0; name[j] && j < sizeof found_key - 1; j++)
                    found_key[j] = name[j];
                found_key[j] = 0;
            }
        }
        RegCloseKey(k);
    }
    RegCloseKey(net);
    return r;
}

static const struct ring_hdr *find_ring(int report)
{
    if (have_addr) {
        const struct ring_hdr *r = ring_check(o_addr);
        if (!r && report) {
            sbegin(); sput("no log ring at "); sputx(o_addr); semit();
        }
        return r;
    }
    return ring_from_registry(report);
}

/* ---- the dump ---- */

/* copies the ring and returns the first and last running count of the text
 * that is certainly intact: bytes the driver may have overwritten during the
 * copy (those after its head moved on, plus one line in flight) are left
 * out, and a partial first line too */
static void snapshot(const struct ring_hdr *r, u32 *from, u32 *to)
{
    const char *text = (const char *)(r + 1);
    u32 h1 = r->head, h2, start, i;

    for (i = 0; i < RING_SIZE; i++)
        snap[i] = ((const volatile char *)text)[i];
    h2 = r->head;
    start = h2 + LINE_MAX_ > RING_SIZE ? h2 + LINE_MAX_ - RING_SIZE : 0;
    if (start > h1)
        start = h1;
    if (start) {
        while (start < h1 && snap[start % RING_SIZE] != '\n')
            start++;
        if (start < h1)
            start++;
    }
    *from = start;
    *to = h1;
}

static int follow(const struct ring_hdr *r, u32 last)
{
    DWORD t0 = GetTickCount();

    for (;;) {
        const char *text;
        u32 h, h2;

        if (o_secs && GetTickCount() - t0 >= o_secs * 1000u)
            return 0;
        Sleep(POLL_MS);
        if (!ring_check((u32)r)) {
            /* the driver went away; wait for it to come back */
            sbegin(); sput("the log ring at "); sputx((u32)r); sput(" went away"); semit();
            r = NULL;
            while (!r) {
                if (o_secs && GetTickCount() - t0 >= o_secs * 1000u)
                    return 1;
                Sleep(1000);
                r = find_ring(0);
            }
            sbegin(); sput("log ring at "); sputx((u32)r); semit();
            last = 0;
        }
        text = (const char *)(r + 1);
        h = r->head;
        if (h == last)
            continue;
        if (h < last) {
            sbegin(); sput("the ring restarted (the driver was loaded again)"); semit();
            last = 0;
        }
        if (h - last > RING_SIZE - LINE_MAX_) {
            u32 lost = h - last - (RING_SIZE - LINE_MAX_);
            sbegin(); sputu(lost); sput(" bytes lost (the driver logged faster than "
                                        "the tool read)"); semit();
            last += lost;
        }
        emit_text(text, RING_SIZE, last, h);
        h2 = r->head;
        if (h2 - last > RING_SIZE - LINE_MAX_) {
            sbegin(); sput("the ring overtook the copy; the lines above may be garbled"); semit();
        }
        last = h;
    }
}

/* ---- command line ---- */

static char *args[16];
static int nargs;
static char cmd[1024];

static void split(void)
{
    const char *c = GetCommandLineA();
    unsigned n = 0;
    int q = 0;

    /* skip the program's name */
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; }
    else while (*c && *c != ' ' && *c != '\t') c++;
    while (*c && n < sizeof cmd - 1 && nargs < 16) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c) break;
        args[nargs++] = cmd + n;
        while (*c && n < sizeof cmd - 1 && (q || (*c != ' ' && *c != '\t'))) {
            if (*c == '"') q = !q;
            else cmd[n++] = *c;
            c++;
        }
        cmd[n++] = 0;
    }
}

static int is(const char *a, const char *opt)
{
    /* case-insensitive, '/' or '-' */
    if (*a != '/' && *a != '-') return 0;
    a++; opt++;
    for (; *a && *opt; a++, opt++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        if (x != *opt) return 0;
    }
    return !*a && !*opt;
}

static int parse_dec(const char *s, u32 *out)
{
    u32 v = 0;
    if (*s < '0' || *s > '9') return 0;
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (u32)(*s - '0');
    *out = v;
    return !*s;
}

static int usage(void)
{
    static const char u[] =
        "usage: E1KLOG [/o FILE] [/a] [/c] [/follow [SECS]] [/addr HEX]\r\n"
        "dumps the log ring of W98E1KE.SYS (found through the LogRing value of its\r\n"
        "driver key under HKLM\\System\\CurrentControlSet\\Services\\Class\\Net);\r\n"
        "/c adds the driver's breadcrumbs\r\n";
    wr(GetStdHandle(STD_ERROR_HANDLE), u, sizeof u - 1);
    return 2;
}

static int run(void)
{
    const struct ring_hdr *r;
    u32 from, to;
    int i;

    split();
    for (i = 0; i < nargs; i++) {
        if (is(args[i], "/o") && i + 1 < nargs) o_file = args[++i];
        else if (is(args[i], "/a")) o_append = 1;
        else if (is(args[i], "/c")) o_crumbs = 1;
        else if (is(args[i], "/follow")) {
            o_follow = 1;
            if (i + 1 < nargs && parse_dec(args[i + 1], &o_secs)) i++;
        } else if (is(args[i], "/addr") && i + 1 < nargs && parse_hex(args[i + 1], &o_addr)) {
            have_addr = 1;
            i++;
        } else
            return usage();
    }

    h_out = h_status = GetStdHandle(STD_OUTPUT_HANDLE);
    if (o_file) {
        h_out = CreateFileA(o_file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            o_append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h_out == INVALID_HANDLE_VALUE) {
            sbegin(); sput("cannot open "); sput(o_file); semit();
            return 3;
        }
        if (o_append)
            SetFilePointer(h_out, 0, NULL, FILE_END);
    }

    r = find_ring(1);
    if (!r) {
        sbegin(); sput("no log ring found: is W98E1KE.SYS loaded?"); semit();
        return 1;
    }
    snapshot(r, &from, &to);
    sbegin(); sput("log ring at "); sputx((u32)r);
    if (!have_addr) { sput(" (Class\\Net\\"); sput(found_key); sput(")"); }
    sput(", "); sputu(to); sput(" bytes logged, "); sputu(to - from); sput(" shown");
    semit();
    emit_text(snap, RING_SIZE, from, to);
    if (o_crumbs)
        show_crumbs(r);
    if (o_follow)
        return follow(r, to);
    if (o_file)
        CloseHandle(h_out);
    return 0;
}

void __stdcall start(void)
{
    ExitProcess((UINT)run());
}
