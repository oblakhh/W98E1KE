/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * e1kwd.c - E1KWD.EXE, a revert that needs no network, for a setting on a
 * real PC that may leave its only network card dead (docs/testing.md "A
 * revert without the network", tools/README.md). A Win32 GUI-subsystem
 * program without a C runtime and without a window: entry start(), imports
 * from KERNEL32.DLL and USER32.DLL only, audited against Windows 98 SE's
 * exports (tools/gen/check_win32.py).
 *
 *   E1KWD SECONDS REGFILE
 *
 * Meant to be started once by Windows from
 * HKLM\Software\Microsoft\Windows\CurrentVersion\RunServicesOnce, written by
 * the same .REG file as the risky setting (Windows deletes the value at that
 * start, so it fires once). An entry there that does not return holds up the
 * start, so the program starts a detached copy of itself ("/c SECONDS
 * REGFILE") and returns at once. The copy:
 *
 *   1. deletes C:\E1K\OK.FLG;
 *   2. waits up to SECONDS for C:\E1K\OK.FLG to appear again (put there
 *      through RCAGENT once the PC answers): then it exits, nothing done;
 *   3. otherwise saves the driver's log with C:\E1K\E1KLOG.EXE /c /o
 *      C:\E1K\WDE1K.LOG (up to 60 s), merges REGFILE with
 *      C:\WINDOWS\REGEDIT.EXE /s REGFILE (up to 60 s), and restarts Windows
 *      (ExitWindowsEx EWX_REBOOT; after 120 s more with EWX_FORCE as well).
 *
 * Every step is a line in C:\E1K\E1KWD.LOG (appended), with the seconds since
 * the copy started. The paths are fixed: the program, E1KLOG.EXE and the
 * flag live in C:\E1K. Exit code: 0 done (or the copy started), 2 bad
 * arguments, 3 the copy did not start.
 */
#include <windows.h>

static const char flag[] = "C:\\E1K\\OK.FLG";
static HANDLE logf = INVALID_HANDLE_VALUE;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void out(const char *s)
{
    DWORD w;
    if (logf != INVALID_HANDLE_VALUE) {
        WriteFile(logf, s, (DWORD)slen(s), &w, NULL);
        FlushFileBuffers(logf);
    }
}

static void outnum(unsigned v)
{
    char b[12]; int i = 11; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    out(b + i);
}

static void stamp(const char *what, unsigned t0)
{
    out("e1kwd: ");
    outnum((GetTickCount() - t0) / 1000);
    out(" s: ");
    out(what);
    out("\r\n");
}

static const char *skipsp(const char *p) { while (*p == ' ') p++; return p; }
static const char *skiparg(const char *p)
{
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    return p;
}

/* run CMD (writable, CreateProcessA may change it) and wait up to MS */
static int run_wait(char *cmd, STARTUPINFOA *si, DWORD ms)
{
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, si, &pi))
        return 0;
    WaitForSingleObject(pi.hProcess, ms);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

void __stdcall start(void)
{
    char cmd[600], self[MAX_PATH];
    const char *p = skipsp(skiparg(GetCommandLineA())), *args;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    unsigned secs = 0, t0;
    int child = 0, i, n;

    logf = CreateFileA("C:\\E1K\\E1KWD.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf != INVALID_HANDLE_VALUE)
        SetFilePointer(logf, 0, NULL, FILE_END);
    out("e1kwd: command line ");
    out(GetCommandLineA());
    out("\r\n");
    for (i = 0; i < (int)sizeof si; i++) ((char *)&si)[i] = 0;
    si.cb = sizeof si;
    if (p[0] == '/' && p[1] == 'c' && p[2] == ' ') { child = 1; p = skipsp(p + 3); }
    args = p;
    while (*p >= '0' && *p <= '9' && secs < 100000u) secs = secs * 10 + (unsigned)(*p++ - '0');
    p = skipsp(p);
    if (!secs || !*p) {
        out("e1kwd: bad arguments (E1KWD SECONDS REGFILE)\r\n");
        ExitProcess(2);
    }
    if (!child) {
        /* the detached copy: "SELF" /c SECONDS REGFILE */
        GetModuleFileNameA(NULL, self, sizeof self);
        n = 0;
        cmd[n++] = '"';
        for (i = 0; self[i] && n < 300; i++) cmd[n++] = self[i];
        cmd[n++] = '"'; cmd[n++] = ' '; cmd[n++] = '/'; cmd[n++] = 'c'; cmd[n++] = ' ';
        for (i = 0; args[i] && n < 590; i++) cmd[n++] = args[i];
        cmd[n] = 0;
        out("e1kwd: starting the child: ");
        out(cmd);
        out("\r\n");
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            out("e1kwd: CreateProcess failed\r\n");
            ExitProcess(3);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(logf);
        ExitProcess(0);
    }
    t0 = GetTickCount();
    DeleteFileA(flag);
    out("e1kwd: started, ");
    outnum(secs);
    out(" s for C:\\E1K\\OK.FLG, else REGEDIT /s ");
    out(p);
    out("\r\n");
    while (GetTickCount() - t0 < secs * 1000u) {
        if (GetFileAttributesA(flag) != 0xFFFFFFFFu) {
            stamp("OK.FLG there, nothing to do", t0);
            CloseHandle(logf);
            ExitProcess(0);
        }
        Sleep(1000);
    }
    stamp("no OK.FLG: the driver's log to C:\\E1K\\WDE1K.LOG, then the revert", t0);
    {
        static char lc[] = "C:\\E1K\\E1KLOG.EXE /c /o C:\\E1K\\WDE1K.LOG";
        stamp(run_wait(lc, &si, 60000) ? "E1KLOG done" : "E1KLOG did not start", t0);
    }
    stamp("reverting", t0);
    n = 0;
    {
        const char *re = "C:\\WINDOWS\\REGEDIT.EXE /s ";
        for (i = 0; re[i]; i++) cmd[n++] = re[i];
        for (i = 0; p[i] && n < 590; i++) cmd[n++] = p[i];
        cmd[n] = 0;
    }
    stamp(run_wait(cmd, &si, 60000) ? "REGEDIT done" : "REGEDIT did not start", t0);
    Sleep(2000);
    stamp(ExitWindowsEx(EWX_REBOOT, 0) ? "restart asked" : "ExitWindowsEx failed", t0);
    Sleep(120000);
    stamp("still running: forced restart", t0);
    ExitWindowsEx(EWX_REBOOT | EWX_FORCE, 0);
    ExitProcess(0);
}
