/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * devcycle.c - DEVCYCL.EXE, a device disabled and enabled again without
 * Device Manager, for Windows 98 SE (docs/testing.md "Disable and enable, a forced
 * reset", tools/README.md).
 * A Win32 GUI-subsystem program without a C runtime and without a window:
 * entry start(), imports from KERNEL32.DLL and CFGMGR32.DLL only, audited
 * against Windows 98 SE's exports (tools/gen/check_win32.py).
 *
 *   DEVCYCL [-l LOGFILE] [-f FLAGS] DEVICEID [SECONDS]
 *
 *   DEVICEID  the device instance ID, as Windows 98 names it under
 *             HKLM\Enum, e.g. PCI\VEN_8086&DEV_1502&SUBSYS_...&REV_04\3&...
 *   SECONDS   between the disable and the enable (default 10)
 *   -l FILE   append the result lines to FILE (default C:\DEVCYCL.LOG)
 *   -f FLAGS  CM_Disable_DevNode's flags, decimal (default 0, CM_DISABLE_POLITE)
 *
 * The steps: CM_Locate_DevNodeA, CM_Get_DevNode_Status, CM_Disable_DevNode,
 * the status again, the wait, CM_Enable_DevNode, the status once a second
 * for up to 30 s until DN_STARTED is set. Each step is logged with its CR_
 * code (0 is CR_SUCCESS), the status and problem number, and the time since
 * the start in milliseconds (GetTickCount). Exit code: 0 when the device is
 * started again, 1 when a call failed or it did not start, 2 on a usage
 * error.
 *
 * Because the program has no console, it is meant to be started without
 * waiting for it (RCAGENT's `run` without --wait) when the device is the
 * agent's own network card: the network is gone while it runs.
 */
#include <windows.h>
#include <cfgmgr32.h>

typedef unsigned int u32;

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

static const char *o_log = "C:\\DEVCYCL.LOG";
static DWORD t0;
static char line[512];
static u32 ll;

static void put(const char *s) { while (*s && ll < sizeof line - 3) line[ll++] = *s++; }
static void putu(u32 v)
{
    char t[12];
    int i = 0;
    do { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v);
    while (i && ll < sizeof line - 3) line[ll++] = t[--i];
}
static void putx8(u32 v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) {
        char c[2] = { "0123456789abcdef"[(v >> i) & 15], 0 };
        put(c);
    }
}

static void begin(void)
{
    ll = 0;
    put("devcycl ");
    putu(GetTickCount() - t0);
    put(" ms: ");
}

static void emit(void)
{
    DWORD w;
    HANDLE h;

    line[ll++] = '\r';
    line[ll++] = '\n';
    h = CreateFileA(o_log, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        WriteFile(h, line, ll, &w, NULL);
        CloseHandle(h);
    }
    ll = 0;
}

static void logcr(const char *what, CONFIGRET cr)
{
    begin();
    put(what);
    put(" cr=");
    putu((u32)cr);
    put(cr == CR_SUCCESS ? " (CR_SUCCESS)" : "");
    emit();
}

/* the status line; returns the status flags (0 when the call failed) */
static ULONG status(DEVINST dn, const char *when)
{
    ULONG st = 0, prob = 0;
    CONFIGRET cr = CM_Get_DevNode_Status(&st, &prob, dn, 0);

    begin();
    put("status ");
    put(when);
    put(" cr=");
    putu((u32)cr);
    put(" status=");
    putx8(st);
    put(st & DN_STARTED ? " started" : " not-started");
    put(" problem=");
    putu(prob);
    emit();
    return cr == CR_SUCCESS ? st : 0;
}

static u32 parse_u(const char *s, const char *e, int *ok)
{
    u32 v = 0;
    *ok = s < e;
    for (; s < e; s++) {
        if (*s < '0' || *s > '9') { *ok = 0; return 0; }
        v = v * 10 + (u32)(*s - '0');
    }
    return v;
}

/* the next blank-separated word of the command line, [*s, *e) */
static const char *word(const char *p, const char **s, const char **e)
{
    while (*p == ' ' || *p == '\t') p++;
    *s = p;
    if (*p == '"') {
        *s = ++p;
        while (*p && *p != '"') p++;
        *e = p;
        if (*p) p++;
    } else {
        while (*p && *p != ' ' && *p != '\t') p++;
        *e = p;
    }
    return p;
}

static int run(void)
{
    static char logbuf[MAX_PATH], id[MAX_DEVICE_ID_LEN + 1];
    const char *p = GetCommandLineA(), *s, *e;
    u32 secs = 10, flags = 0, i;
    int ok, have_id = 0, have_secs = 0;
    DEVINST dn = 0;
    CONFIGRET cr;

    t0 = GetTickCount();
    p = word(p, &s, &e);                    /* the program's own name */
    for (;;) {
        p = word(p, &s, &e);
        if (s == e)
            break;
        if (e - s == 2 && s[0] == '-' && (s[1] == 'l' || s[1] == 'f')) {
            char o = s[1];
            p = word(p, &s, &e);
            if (s == e)
                return 2;
            if (o == 'l') {
                if (e - s >= (int)sizeof logbuf)
                    return 2;
                for (i = 0; s + i < e; i++) logbuf[i] = s[i];
                logbuf[i] = 0;
                o_log = logbuf;
            } else {
                flags = parse_u(s, e, &ok);
                if (!ok)
                    return 2;
            }
        } else if (!have_id) {
            if (e - s > MAX_DEVICE_ID_LEN)
                return 2;
            for (i = 0; s + i < e; i++) id[i] = s[i];
            id[i] = 0;
            have_id = 1;
        } else if (!have_secs) {
            secs = parse_u(s, e, &ok);
            if (!ok)
                return 2;
            have_secs = 1;
        } else
            return 2;
    }
    if (!have_id)
        return 2;

    begin();
    put("device ");
    put(id);
    put(", ");
    putu(secs);
    put(" s disabled, disable flags ");
    putu(flags);
    emit();
    cr = CM_Locate_DevNodeA(&dn, id, CM_LOCATE_DEVNODE_NORMAL);
    logcr("CM_Locate_DevNodeA", cr);
    if (cr != CR_SUCCESS)
        return 1;
    status(dn, "before");
    cr = CM_Disable_DevNode(dn, flags);
    logcr("CM_Disable_DevNode", cr);
    status(dn, "after the disable");
    Sleep(secs * 1000u);
    cr = CM_Enable_DevNode(dn, 0);
    logcr("CM_Enable_DevNode", cr);
    for (i = 0; i <= 30; i++) {
        if (status(dn, i ? "after the enable, again" : "after the enable") & DN_STARTED) {
            begin();
            put("started again");
            emit();
            return cr == CR_SUCCESS ? 0 : 1;
        }
        Sleep(1000);
    }
    begin();
    put("not started 30 s after the enable");
    emit();
    return 1;
}

void __stdcall start(void)
{
    ExitProcess((UINT)run());
}
