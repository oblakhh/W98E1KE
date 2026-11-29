#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""nettest.py - the host side of tools/win98/nettest (docs/testing.md "The network suite").

  nettest.py server [--bind 127.0.0.1] [--port 13101] [--log FILE]
  nettest.py up|down [--host H] [--port P] [--bytes N]   # a client, for loopback tests
  nettest.py rtt [--host H] [--port P] [--count N] [--size S]
  nettest.py pattern N                                   # the first N bytes of the pattern, hex

The server listens on TCP and UDP on the same port. On the e1000e's test
network the guest reaches it at 10.0.3.4 (or the gateway 10.0.3.2), which
QEMU's user network maps to the host's 127.0.0.1 (docs/development.md "The test network").

TCP protocol: the client sends one line "NT1 up N\\n" or "NT1 down N\\n".
  up:   the client sends N bytes of the pattern and shuts its side down; the
        server answers "ok bytes=R bad=B us=T\\n" (R bytes received, B of them
        not the pattern, T microseconds from the first to the last byte) and
        closes.
  down: the server sends N bytes of the pattern and closes.
The pattern is a 64 KiB block repeated from offset 0: 16384 little-endian
32-bit words of the xorshift32 sequence from 0x2545F491 (x ^= x << 13;
x ^= x >> 17; x ^= x << 5; each word is x after the step).
UDP: every datagram is echoed back unchanged to its sender.

Every result is one line of key=value pairs; the client modes end with a
"done" line. Standard library only; run with python3 -I.
"""
import argparse
import socket
import statistics
import sys
import threading
import time

PORT = 13101
BLOCK = 65536


def make_block():
    x = 0x2545F491
    out = bytearray()
    for _ in range(BLOCK // 4):
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        out += x.to_bytes(4, "little")
    return bytes(out)


PATTERN = make_block()
PATTERN2 = PATTERN + PATTERN


def count_bad(off, chunk):
    """bytes of chunk (received at stream offset off) that differ from the pattern"""
    bad = 0
    mv = memoryview(chunk)
    i = 0
    while i < len(mv):
        o = (off + i) % BLOCK
        n = min(len(mv) - i, BLOCK)
        if mv[i:i + n] != PATTERN2[o:o + n]:
            exp = PATTERN2[o:o + n]
            bad += sum(1 for a, b in zip(mv[i:i + n], exp) if a != b)
        i += n
    return bad


def log(args, line):
    line = "%s %s" % (time.strftime("%Y-%m-%dT%H:%M:%S"), line)
    print(line, flush=True)
    if args.log:
        with open(args.log, "a") as f:
            f.write(line + "\n")


def tcp_session(args, conn, peer):
    # Windows 98 in the VM can stop reading for minutes while its disk
    # cache writes back (docs/testing.md "The network suite")
    conn.settimeout(600)
    try:
        f = b""
        while b"\n" not in f and len(f) < 64:
            d = conn.recv(64 - len(f))
            if not d:
                return
            f += d
        line, rest = f.split(b"\n", 1)
        parts = line.decode("ascii", "replace").split()
        if len(parts) != 3 or parts[0] != "NT1" or parts[1] not in ("up", "down"):
            conn.sendall(b"error bad request\n")
            log(args, "tcp peer=%s:%d error=bad-request line=%r" % (peer[0], peer[1], line[:40]))
            return
        n = int(parts[2])
        if parts[1] == "up":
            got = len(rest)
            bad = count_bad(0, rest)
            t0 = time.monotonic() if rest else None
            t1 = t0
            while True:
                d = conn.recv(262144)
                if not d:
                    break
                if t0 is None:
                    t0 = time.monotonic()
                bad += count_bad(got, d)
                got += len(d)
                t1 = time.monotonic()
            us = int(((t1 or 0) - (t0 or 0)) * 1e6)
            conn.sendall(b"ok bytes=%d bad=%d us=%d\n" % (got, bad, us))
            log(args, "tcp peer=%s:%d mode=up want=%d bytes=%d bad=%d us=%d"
                % (peer[0], peer[1], n, got, bad, us))
        else:
            sent = 0
            t0 = time.monotonic()
            while sent < n:
                o = sent % BLOCK
                k = min(n - sent, BLOCK)
                sent += conn.send(PATTERN2[o:o + k])
            conn.shutdown(socket.SHUT_WR)
            # wait for the client to close, so the last bytes are not reset away
            conn.settimeout(30)
            try:
                while conn.recv(4096):
                    pass
            except OSError:
                pass
            us = int((time.monotonic() - t0) * 1e6)
            log(args, "tcp peer=%s:%d mode=down bytes=%d us=%d" % (peer[0], peer[1], sent, us))
    except (OSError, ValueError) as e:
        log(args, "tcp peer=%s:%d error=%s" % (peer[0], peer[1], str(e).replace(" ", "_")))
    finally:
        conn.close()


def serve(args):
    t = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    t.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    t.bind((args.bind, args.port))
    t.listen(8)
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind((args.bind, args.port))

    def udp_loop():
        n = 0
        while True:
            d, a = u.recvfrom(65536)
            u.sendto(d, a)
            n += 1
            if n % 10000 == 0:
                log(args, "udp echoed=%d last_peer=%s:%d" % (n, a[0], a[1]))

    threading.Thread(target=udp_loop, daemon=True).start()
    log(args, "server tcp+udp %s:%d" % (args.bind, args.port))
    while True:
        c, a = t.accept()
        threading.Thread(target=tcp_session, args=(args, c, a), daemon=True).start()


def client_tcp(args):
    s = socket.create_connection((args.host, args.port), 10)
    s.settimeout(60)
    n = args.bytes
    s.sendall(b"NT1 %s %d\n" % (args.mode.encode(), n))
    t0 = time.monotonic()
    if args.mode == "up":
        sent = 0
        while sent < n:
            o = sent % BLOCK
            k = min(n - sent, BLOCK)
            sent += s.send(PATTERN2[o:o + k])
        s.shutdown(socket.SHUT_WR)
        reply = b""
        while True:
            d = s.recv(256)
            if not d:
                break
            reply += d
        secs = time.monotonic() - t0
        kv = dict(p.split("=", 1) for p in reply.decode().split()[1:]) if reply.startswith(b"ok") else {}
        ok = kv.get("bytes") == str(n) and kv.get("bad") == "0"
        print("nettest mode=tcp-up bytes=%d secs=%.6f mbit=%.3f server_bytes=%s bad=%s result=%s"
              % (sent, secs, sent * 8 / secs / 1e6, kv.get("bytes", "?"), kv.get("bad", "?"),
                 "ok" if ok else "fail"))
    else:
        got = bad = 0
        while True:
            d = s.recv(262144)
            if not d:
                break
            bad += count_bad(got, d)
            got += len(d)
        secs = time.monotonic() - t0
        ok = got == n and bad == 0
        print("nettest mode=tcp-down bytes=%d secs=%.6f mbit=%.3f bad=%d result=%s"
              % (got, secs, got * 8 / secs / 1e6, bad, "ok" if ok else "fail"))
    s.close()
    print("done")
    return 0 if ok else 1


def client_rtt(args):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    s.connect((args.host, args.port))
    rtts, lost = [], 0
    pad = PATTERN[:max(0, args.size - 8)]
    for i in range(args.count):
        msg = i.to_bytes(4, "little") + b"NT1R" + pad
        t0 = time.perf_counter()
        s.send(msg)
        try:
            while True:
                d = s.recv(65536)
                if d[:4] == msg[:4]:
                    break
            rtts.append((time.perf_counter() - t0) * 1e6)
        except socket.timeout:
            lost += 1
    rtts.sort()
    q = lambda p: int(rtts[min(len(rtts) - 1, int(len(rtts) * p))]) if rtts else -1
    print("nettest mode=udp-rtt count=%d size=%d lost=%d min_us=%d median_us=%d p99_us=%d max_us=%d result=%s"
          % (args.count, len(msg), lost, q(0), int(statistics.median(rtts)) if rtts else -1,
             q(0.99), q(1.0) if rtts else -1, "ok" if lost == 0 else "fail"))
    print("done")
    return 0 if lost == 0 else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("mode", choices=["server", "up", "down", "rtt", "pattern"])
    ap.add_argument("n", nargs="?", type=int, default=16)
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--bytes", type=int, default=100 * 1024 * 1024)
    ap.add_argument("--count", type=int, default=1000)
    ap.add_argument("--size", type=int, default=64)
    ap.add_argument("--log", help="server: append the result lines to this file too")
    args = ap.parse_args(argv[1:])
    if args.mode == "pattern":
        print(PATTERN[:args.n].hex())
        return 0
    if args.mode == "server":
        try:
            serve(args)
        except KeyboardInterrupt:
            return 0
    if args.mode == "rtt":
        return client_rtt(args)
    return client_tcp(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
