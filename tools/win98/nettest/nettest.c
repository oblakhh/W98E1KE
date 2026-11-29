/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 W98E1KE contributors
 *
 * nettest.exe - network test program for Windows 98 SE (docs/testing.md
 * "The network suite", tools/README.md). A Win32 console program without a C runtime:
 * entry start(), imports from KERNEL32.DLL and WSOCK32.DLL (Winsock 1.1)
 * only, audited against Windows 98 SE's exports (tools/gen/check_win32.py).
 *
 *   NETTEST [options] up | down | rtt | get PATH | sum FILE | version
 *
 *   up        TCP: send -n bytes (default 104857600) to the server
 *   down      TCP: receive -n bytes from the server
 *   rtt       UDP: -n probes (default 1000) of -s bytes (default 64), one at a
 *             time, each waiting up to -t ms (default 1000) for its echo;
 *             min, median, p99 and max round trip in microseconds
 *             (QueryPerformanceCounter)
 *   get PATH  HTTP/1.0 GET of PATH from -h:-p (default port 80): bytes and
 *             CRC-32 of the body; -f FILE saves it
 *   sum FILE  bytes and CRC-32 of a file (the CRC of zlib, cksum -a crc32b)
 *
 *   -h IP     the server (default 10.0.3.2 for up, down and rtt: the e1000e's
 *             network's gateway, which QEMU maps to the host's 127.0.0.1;
 *             10.0.3.4 for get: the host's web server forwarded to port 80)
 *   -p PORT   default 13101 (80 for get)
 *   -b IP     bind to this local address first, so the traffic leaves
 *             through that card (e.g. -b 10.0.3.15, the e1000e's lease)
 *   -w BYTES  SO_SNDBUF and SO_RCVBUF
 *   -i MS     rtt: pause between probes (default 0)
 *   -o FILE   append the result lines to FILE as well
 *
 * The server is tools/linux/nettest.py (its docstring has the protocol and
 * the data pattern, which both sides check byte for byte). Output: one line
 * "nettest mode=... key=value ... result=ok|fail", then "done rc=N"; the exit
 * code is N (0 ok, 1 test failed, 2 usage, 3 network or file error).
 */
#include <windows.h>
#include <winsock.h>

typedef unsigned long long u64;
typedef unsigned int u32;

/* gcc may emit calls to these */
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

#define BLOCK 65536u
static unsigned char pat[2 * BLOCK];      /* the pattern block, twice */
static unsigned char buf[BLOCK];
static u32 crctab[256];
static LARGE_INTEGER qpf;

/* options */
static const char *o_host, *o_bind, *o_out, *o_file;
static u32 o_port, o_n, o_size = 64, o_win, o_timeout = 1000, o_interval;
static int have_n;

/* ---- output ---- */
static char line[1024];
static u32 ll;

static void put(const char *s) { while (*s && ll < sizeof line - 3) line[ll++] = *s++; }
static void putu(u64 v)
{
    char t[24];
    int i = 0;
    do { t[i++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v);
    while (i && ll < sizeof line - 3) line[ll++] = t[--i];
}
static void putx8(u32 v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) {
        char c[2] = { "0123456789ABCDEF"[(v >> i) & 15], 0 };
        put(c);
    }
}
static void kv(const char *k, u64 v) { put(" "); put(k); put("="); putu(v); }
static void kvs(const char *k, const char *v) { put(" "); put(k); put("="); put(v); }
/* v/1000 with three decimals */
static void kvmilli(const char *k, u64 v)
{
    put(" "); put(k); put("="); putu(v / 1000); put(".");
    v %= 1000;
    putu(v / 100); putu(v / 10 % 10); putu(v % 10);
}

static void emit(void)
{
    DWORD w;
    line[ll++] = '\r';
    line[ll++] = '\n';
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, ll, &w, NULL);
    if (o_out) {
        HANDLE h = CreateFileA(o_out, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            SetFilePointer(h, 0, NULL, FILE_END);
            WriteFile(h, line, ll, &w, NULL);
            CloseHandle(h);
        }
    }
    ll = 0;
}

static void begin(const char *mode)
{
    ll = 0;
    put("nettest mode=");
    put(mode);
}

static int finish(int rc)
{
    kvs("result", rc ? "fail" : "ok");
    emit();
    put("done rc=");
    putu((u32)rc);
    emit();
    return rc;
}

static int neterr(const char *what)
{
    kvs("error", what);
    kv("wsa", (u32)WSAGetLastError());
    return finish(3);
}

/* ---- helpers ---- */
static u64 now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (u64)t.QuadPart;
}
static u64 to_us(u64 ticks) { return ticks * 1000000u / (u64)qpf.QuadPart; }

static void init_tables(void)
{
    u32 i, j, x = 0x2545F491u;
    for (i = 0; i < 256; i++) {
        u32 c = i;
        for (j = 0; j < 8; j++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crctab[i] = c;
    }
    for (i = 0; i < BLOCK; i += 4) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        pat[i] = (unsigned char)x;
        pat[i + 1] = (unsigned char)(x >> 8);
        pat[i + 2] = (unsigned char)(x >> 16);
        pat[i + 3] = (unsigned char)(x >> 24);
    }
    memcpy(pat + BLOCK, pat, BLOCK);
}

static u32 crc32(u32 crc, const unsigned char *p, u32 n)
{
    crc = ~crc;
    while (n--)
        crc = crctab[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static u32 count_bad(u64 off, const unsigned char *p, u32 n)
{
    const unsigned char *e = pat + (u32)(off % BLOCK);
    u32 i, bad = 0;
    for (i = 0; i < n; i++)
        bad += p[i] != e[i];
    return bad;
}

static u32 parse_u(const char *s, int *ok)
{
    u32 v = 0;
    *ok = *s != 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') { *ok = 0; return 0; }
        v = v * 10 + (u32)(*s - '0');
    }
    return v;
}

static int streq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

/* wait until s is readable: 1 yes, 0 timeout, -1 error */
static int readable(SOCKET s, u32 ms)
{
    fd_set r;
    struct timeval tv;
    FD_ZERO(&r);
    FD_SET(s, &r);
    tv.tv_sec = (long)(ms / 1000);
    tv.tv_usec = (long)(ms % 1000 * 1000);
    return select(0, &r, NULL, NULL, &tv);
}

static SOCKET open_socket(int type, int *err)
{
    struct sockaddr_in a;
    SOCKET s = socket(AF_INET, type, 0);
    *err = 0;
    if (s == INVALID_SOCKET) { *err = 1; return s; }
    if (o_win) {
        int w = (int)o_win;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char *)&w, sizeof w);
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&w, sizeof w);
    }
    if (o_bind) {
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = inet_addr(o_bind);
        if (bind(s, (struct sockaddr *)&a, sizeof a) == SOCKET_ERROR) { *err = 2; return s; }
    }
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)o_port);
    a.sin_addr.s_addr = inet_addr(o_host);
    if (connect(s, (struct sockaddr *)&a, sizeof a) == SOCKET_ERROR) { *err = 3; return s; }
    return s;
}

static const char *open_err[] = { "", "socket", "bind", "connect" };

static void put_ends(void)
{
    if (o_bind) kvs("local", o_bind);
    kvs("host", o_host);
    kv("port", o_port);
}

static int send_all(SOCKET s, const char *p, int n)
{
    while (n > 0) {
        int k = send(s, p, n, 0);
        if (k == SOCKET_ERROR) return -1;
        p += k;
        n -= k;
    }
    return 0;
}

/* "key=" value in a reply line, or -1 */
static long long reply_val(const char *r, const char *key)
{
    const char *p;
    for (p = r; *p; p++) {
        const char *k = key, *q = p;
        while (*k && *q == *k) { k++; q++; }
        if (!*k && (p == r || p[-1] == ' ')) {
            long long v = 0;
            if (*q < '0' || *q > '9') return -1;
            while (*q >= '0' && *q <= '9') v = v * 10 + (*q++ - '0');
            return v;
        }
    }
    return -1;
}

static int mode_tcp(int up)
{
    int err, rc;
    char hdr[48];
    u64 t0, t1, us, done = 0, bad = 0;
    u32 hl = 0;
    SOCKET s;

    begin(up ? "tcp-up" : "tcp-down");
    put_ends();
    s = open_socket(SOCK_STREAM, &err);
    if (err) return neterr(open_err[err]);
    /* the request line */
    {
        const char *m = up ? "NT1 up " : "NT1 down ";
        char t[16];
        int i = 0;
        u32 v = o_n;
        while (*m) hdr[hl++] = *m++;
        do { t[i++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (i) hdr[hl++] = t[--i];
        hdr[hl++] = '\n';
    }
    if (send_all(s, hdr, (int)hl)) return neterr("send");
    t0 = now();
    if (up) {
        char reply[128];
        u32 rl = 0;
        long long rb, rbad;
        while (done < o_n) {
            u32 off = (u32)(done % BLOCK), k = o_n - (u32)done;
            int n;
            if (k > 32768) k = 32768;
            n = send(s, (const char *)pat + off, (int)k, 0);
            if (n == SOCKET_ERROR) { kv("bytes", done); return neterr("send"); }
            done += (u32)n;
        }
        shutdown(s, 1);
        for (;;) {
            int r = readable(s, 120000), n;
            if (r <= 0) { kv("bytes", done); return neterr(r ? "select" : "reply-timeout"); }
            n = recv(s, reply + rl, (int)(sizeof reply - 1 - rl), 0);
            if (n == SOCKET_ERROR) { kv("bytes", done); return neterr("recv"); }
            if (n == 0) break;
            rl += (u32)n;
            if (rl >= sizeof reply - 1) break;
        }
        t1 = now();
        reply[rl] = 0;
        rb = reply_val(reply, "bytes=");
        rbad = reply_val(reply, "bad=");
        us = to_us(t1 - t0);
        kv("bytes", done);
        kv("us", us);
        kvmilli("mbit", us ? done * 8000u / us : 0);
        kv("server_bytes", rb < 0 ? 0 : (u64)rb);
        kv("bad", rbad < 0 ? 0 : (u64)rbad);
        rc = !(rb == (long long)o_n && rbad == 0);
    } else {
        for (;;) {
            int r = readable(s, 60000), n;
            if (r <= 0) { kv("bytes", done); return neterr(r ? "select" : "timeout"); }
            n = recv(s, (char *)buf, BLOCK, 0);
            if (n == SOCKET_ERROR) { kv("bytes", done); return neterr("recv"); }
            if (n == 0) break;
            bad += count_bad(done, buf, (u32)n);
            done += (u32)n;
        }
        t1 = now();
        us = to_us(t1 - t0);
        kv("bytes", done);
        kv("us", us);
        kvmilli("mbit", us ? done * 8000u / us : 0);
        kv("bad", bad);
        rc = !(done == o_n && bad == 0);
    }
    closesocket(s);
    return finish(rc);
}

/* shell sort of u32 */
static void sort_u32(u32 *a, u32 n)
{
    u32 gap, i, j;
    for (gap = n / 2; gap; gap /= 2)
        for (i = gap; i < n; i++) {
            u32 v = a[i];
            for (j = i; j >= gap && a[j - gap] > v; j -= gap)
                a[j] = a[j - gap];
            a[j] = v;
        }
}

static int mode_rtt(void)
{
    int err;
    u32 i, got = 0, lost = 0, late = 0, size = o_size;
    u32 *rtt;
    SOCKET s;

    begin("udp-rtt");
    put_ends();
    if (size < 8) size = 8;
    if (size > 1472) size = 1472;
    rtt = VirtualAlloc(NULL, (o_n ? o_n : 1) * 4, MEM_COMMIT, PAGE_READWRITE);
    if (!rtt) { kvs("error", "memory"); return finish(3); }
    s = open_socket(SOCK_DGRAM, &err);
    if (err) return neterr(open_err[err]);
    for (i = 0; i < o_n; i++) {
        u64 t0, t1;
        memcpy(buf, pat, size);
        buf[0] = (unsigned char)i; buf[1] = (unsigned char)(i >> 8);
        buf[2] = (unsigned char)(i >> 16); buf[3] = (unsigned char)(i >> 24);
        buf[4] = 'N'; buf[5] = 'T'; buf[6] = '1'; buf[7] = 'R';
        t0 = now();
        if (send(s, (const char *)buf, (int)size, 0) == SOCKET_ERROR) return neterr("send");
        for (;;) {
            u64 el = to_us(now() - t0) / 1000;
            int r, n;
            unsigned char rb[16];
            if (el >= o_timeout) { lost++; break; }
            r = readable(s, o_timeout - (u32)el);
            if (r < 0) return neterr("select");
            if (r == 0) { lost++; break; }
            n = recv(s, (char *)rb, sizeof rb, 0);
            t1 = now();
            if (n == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEMSGSIZE) n = sizeof rb;   /* truncated: fine */
                else return neterr("recv");
            }
            if (n >= 4 && (u32)(rb[0] | rb[1] << 8 | rb[2] << 16 | (u32)rb[3] << 24) == i) {
                rtt[got++] = (u32)(t1 - t0);
                break;
            }
            late++;       /* the echo of an earlier probe that timed out */
        }
        if (o_interval) Sleep(o_interval);
    }
    closesocket(s);
    kv("count", o_n);
    kv("size", size);
    kv("lost", lost);
    kv("late", late);
    kv("qpc_hz", (u64)qpf.QuadPart);
    if (got) {
        u32 p99 = (u32)((u64)got * 99 / 100);
        sort_u32(rtt, got);
        if (p99 >= got) p99 = got - 1;
        kv("min_us", to_us(rtt[0]));
        kv("median_us", to_us(rtt[got / 2]));
        kv("p99_us", to_us(rtt[p99]));
        kv("max_us", to_us(rtt[got - 1]));
    }
    return finish(lost != 0 || got == 0);
}

static int mode_get(const char *path)
{
    int err, n, status = -1;
    u32 crc = 0, hl = 0;
    u64 body = 0, t0, us;
    long long clen = -1;
    HANDLE f = INVALID_HANDLE_VALUE;
    SOCKET s;
    static char req[600], head[4096];

    begin("http-get");
    put_ends();
    kvs("path", path);
    if (o_file) {
        f = CreateFileA(o_file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) { kvs("error", "create-file"); return finish(3); }
    }
    s = open_socket(SOCK_STREAM, &err);
    if (err) return neterr(open_err[err]);
    {
        u32 i = 0;
        const char *parts[] = { "GET ", path, " HTTP/1.0\r\nHost: ", o_host,
                                "\r\nUser-Agent: W98E1KE nettest\r\n\r\n" };
        u32 k;
        for (k = 0; k < 5; k++)
            for (const char *p = parts[k]; *p && i < sizeof req - 1; p++) req[i++] = *p;
        if (send_all(s, req, (int)i)) return neterr("send");
    }
    t0 = now();
    for (;;) {
        int r = readable(s, 60000);
        unsigned char *p = buf;
        if (r <= 0) { kv("bytes", body); return neterr(r ? "select" : "timeout"); }
        n = recv(s, (char *)buf, BLOCK, 0);
        if (n == SOCKET_ERROR) { kv("bytes", body); return neterr("recv"); }
        if (n == 0) break;
        if (status < 0) {
            /* still in the header */
            u32 k = 0;
            while (k < (u32)n && hl < sizeof head - 1) {
                head[hl++] = (char)buf[k++];
                if (hl >= 4 && head[hl - 4] == '\r' && head[hl - 3] == '\n' &&
                    head[hl - 2] == '\r' && head[hl - 1] == '\n')
                    break;
            }
            head[hl] = 0;
            if (!(hl >= 4 && head[hl - 1] == '\n' && head[hl - 2] == '\r' && head[hl - 3] == '\n')) {
                if (hl >= sizeof head - 1) { kvs("error", "header-too-long"); return finish(3); }
                continue;
            }
            /* "HTTP/1.x NNN" */
            status = 0;
            for (u32 j = 9; j < 12 && head[j] >= '0' && head[j] <= '9'; j++)
                status = status * 10 + (head[j] - '0');
            {
                /* Content-Length, case-insensitive */
                u32 j;
                for (j = 0; j + 15 < hl; j++) {
                    static const char cl[] = "content-length:";
                    u32 m;
                    for (m = 0; m < 15; m++) {
                        char c = head[j + m];
                        if (c >= 'A' && c <= 'Z') c += 32;
                        if (c != cl[m]) break;
                    }
                    if (m == 15) {
                        const char *q = head + j + 15;
                        while (*q == ' ') q++;
                        clen = 0;
                        while (*q >= '0' && *q <= '9') clen = clen * 10 + (*q++ - '0');
                        break;
                    }
                }
            }
            p = buf + k;
            n -= (int)k;
        }
        if (n > 0) {
            DWORD w;
            crc = crc32(crc, p, (u32)n);
            body += (u32)n;
            if (f != INVALID_HANDLE_VALUE && !WriteFile(f, p, (DWORD)n, &w, NULL)) {
                kvs("error", "write-file");
                return finish(3);
            }
        }
    }
    us = to_us(now() - t0);
    closesocket(s);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    kv("status", (u32)(status < 0 ? 0 : status));
    kv("bytes", body);
    if (clen >= 0) kv("content_length", (u64)clen);
    kv("us", us);
    kvmilli("mbit", us ? body * 8000u / us : 0);
    put(" crc32="); putx8(crc);
    if (o_file) kvs("file", o_file);
    return finish(!(status == 200 && (clen < 0 || (u64)clen == body)));
}

static int mode_sum(const char *file)
{
    u32 crc = 0;
    u64 n = 0, t0 = now();
    DWORD got;
    HANDLE f;

    begin("sum");
    kvs("file", file);
    f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        kvs("error", "open");
        kv("win32", GetLastError());
        return finish(3);
    }
    while (ReadFile(f, buf, BLOCK, &got, NULL) && got) {
        crc = crc32(crc, buf, got);
        n += got;
    }
    CloseHandle(f);
    kv("bytes", n);
    put(" crc32="); putx8(crc);
    kv("us", to_us(now() - t0));
    return finish(0);
}

/* ---- command line ---- */
static char cmdline[1024];
static char *argv_[32];

static int split(void)
{
    const char *c = GetCommandLineA();
    char *d = cmdline;
    int argc = 0;
    while (*c && d < cmdline + sizeof cmdline - 2 && argc < 32) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c) break;
        argv_[argc++] = d;
        if (*c == '"') {
            c++;
            while (*c && *c != '"' && d < cmdline + sizeof cmdline - 2) *d++ = *c++;
            if (*c == '"') c++;
        } else {
            while (*c && *c != ' ' && *c != '\t' && d < cmdline + sizeof cmdline - 2) *d++ = *c++;
        }
        *d++ = 0;
    }
    return argc;
}

static int usage(void)
{
    ll = 0;
    put("usage: NETTEST [-h IP] [-p PORT] [-b LOCALIP] [-n N] [-s SIZE] [-w BUF] [-t MS] "
        "[-i MS] [-o OUT] [-f FILE] up|down|rtt|get PATH|sum FILE|version");
    emit();
    put("done rc=2");
    emit();
    return 2;
}

static int run(void)
{
    int argc = split(), i, ok;
    const char *mode = NULL, *arg = NULL;
    WSADATA wd;

    for (i = 1; i < argc; i++) {
        char *a = argv_[i];
        if ((a[0] == '-' || a[0] == '/') && a[1] && !a[2]) {
            if (i + 1 >= argc) return usage();
            char *v = argv_[++i];
            switch (a[1] | 0x20) {
            case 'h': o_host = v; break;
            case 'b': o_bind = v; break;
            case 'o': o_out = v; break;
            case 'f': o_file = v; break;
            case 'p': o_port = parse_u(v, &ok); if (!ok) return usage(); break;
            case 'n': o_n = parse_u(v, &ok); have_n = 1; if (!ok) return usage(); break;
            case 's': o_size = parse_u(v, &ok); if (!ok) return usage(); break;
            case 'w': o_win = parse_u(v, &ok); if (!ok) return usage(); break;
            case 't': o_timeout = parse_u(v, &ok); if (!ok) return usage(); break;
            case 'i': o_interval = parse_u(v, &ok); if (!ok) return usage(); break;
            default: return usage();
            }
        } else if (!mode) {
            mode = a;
        } else if (!arg) {
            arg = a;
        } else {
            return usage();
        }
    }
    if (!mode) return usage();
    init_tables();
    QueryPerformanceFrequency(&qpf);
    if (!qpf.QuadPart) qpf.QuadPart = 1;
    if (streq(mode, "version")) {
        begin("version");
        kvs("version", "1");
        kv("qpc_hz", (u64)qpf.QuadPart);
        return finish(0);
    }
    if (streq(mode, "sum")) return arg ? mode_sum(arg) : usage();
    if (WSAStartup(0x0101, &wd)) {
        begin(mode);
        kvs("error", "wsastartup");
        return finish(3);
    }
    if (!o_host) o_host = streq(mode, "get") ? "10.0.3.4" : "10.0.3.2";
    if (streq(mode, "up") || streq(mode, "down")) {
        if (!o_port) o_port = 13101;
        if (!have_n) o_n = 104857600;
        i = mode_tcp(streq(mode, "up"));
    } else if (streq(mode, "rtt")) {
        if (!o_port) o_port = 13101;
        if (!have_n) o_n = 1000;
        i = mode_rtt();
    } else if (streq(mode, "get") && arg) {
        if (!o_port) o_port = 80;
        i = mode_get(arg);
    } else {
        i = usage();
    }
    WSACleanup();
    return i;
}

void __stdcall start(void)
{
    ExitProcess((UINT)run());
}
