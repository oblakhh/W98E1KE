#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""ftpd.py - a small FTP server for the transfer tests (docs/development.md "The test network").

  ftpd.py --root DIR [--bind 127.0.0.1] [--port 13021]
          [--pasv-addr 10.0.3.2] [--pasv-ports 13050-13053] [--log FILE]
          [--hostfwd-mon SOCK --hostfwd-netdev ID]

Serves DIR read-write to any user name and password, one thread per
client. Meant for 127.0.0.1 behind QEMU's user network, never for a
real network: there is no authentication.

Active mode (PORT, the only mode Windows 98's FTP.EXE knows): the server
connects to the client's data port. Behind QEMU's user network the guest
cannot be reached from the host, and slirp's FTP helper that once
rewrote PORT commands is off in libslirp unless enabled (QEMU 10.2 has no
option for it: a PORT from the guest arrives unchanged). So
with --hostfwd-mon SOCK --hostfwd-netdev ID the server asks QEMU itself:
for each PORT a,b,c,d,p1,p2 it adds a forward from a free port H on the
host's 127.0.0.1 to a.b.c.d:p in the guest on that netdev
(`hostfwd_add ID tcp:127.0.0.1:H-a.b.c.d:p` on QEMU's HMP monitor),
connects to 127.0.0.1:H, and removes the forward after the transfer.
Without --hostfwd-mon, and for a PORT that names the control connection's
own peer address (a client on the host), it connects to that peer at the
port PORT names (never to another address: no FTP bounce).

Passive mode (PASV): listens on 127.0.0.1 on a port of --pasv-ports and
answers with --pasv-addr, the address the guest reaches the host's
127.0.0.1 at: the user network's gateway (10.0.3.2), which QEMU maps to
the host's 127.0.0.1, same port.

TYPE A and TYPE I both transfer bytes unchanged. Every transfer is logged
as one line: "xfer op=RETR|STOR path=... bytes=N secs=S crc32=XXXXXXXX
sha256=...". Standard library only; run with python3 -I.
"""
import argparse
import hashlib
import os
import socket
import sys
import threading
import time
import zlib
from pathlib import Path

LOCK = threading.Lock()
HMP_LOCK = threading.Lock()


def hmp(sock_path, command, timeout=20):
    """one HMP command on QEMU's monitor socket; its output"""
    with HMP_LOCK, socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(timeout)
        s.connect(sock_path)

        def prompt():
            buf = b""
            while not buf.endswith(b"(qemu) "):
                d = s.recv(4096)
                if not d:
                    raise OSError("monitor closed")
                buf += d
            return buf

        prompt()
        s.sendall(command.encode() + b"\n")
        out = prompt().decode(errors="replace").replace("\r", "")
        return "\n".join(l for l in out.split("\n")[1:] if not l.startswith("(qemu)")).strip()


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Session:
    def __init__(self, srv, conn, peer):
        self.srv, self.conn, self.peer = srv, conn, peer
        self.cwd = "/"
        self.port_target = None
        self.port_addr = None
        self.fwd = None
        self.pasv_sock = None
        self.rf = conn.makefile("rb")

    def reply(self, text):
        self.conn.sendall((text + "\r\n").encode("latin-1"))

    def real(self, arg):
        """the host path of a client path, inside the root, or None"""
        p = arg if arg.startswith("/") else self.cwd.rstrip("/") + "/" + arg
        parts = []
        for c in p.replace("\\", "/").split("/"):
            if c in ("", "."):
                continue
            if c == "..":
                if parts:
                    parts.pop()
                continue
            parts.append(c)
        root = self.srv.root
        path = root.joinpath(*parts) if parts else root
        # a case-insensitive match for clients that upper-case names (DOS, Windows 98)
        if not path.exists() and parts:
            q = root
            for c in parts:
                hit = [e for e in q.iterdir() if e.name.lower() == c.lower()] if q.is_dir() else []
                q = hit[0] if hit else q / c
            path = q
        try:
            path.resolve().relative_to(root.resolve())
        except ValueError:
            return None, None
        return path, "/" + "/".join(parts)

    def data_conn(self):
        if self.pasv_sock is not None:
            self.pasv_sock.settimeout(30)
            c, _ = self.pasv_sock.accept()
            self.pasv_sock.close()
            self.pasv_sock = None
            return c
        if self.port_target is None:
            return None
        port, self.port_target = self.port_target, None
        mon = self.srv.hostfwd_mon
        if not mon or self.port_addr == self.peer[0]:
            return socket.create_connection((self.peer[0], port), 30)
        h = free_port()
        rule = "tcp:127.0.0.1:%d-%s:%d" % (h, self.port_addr, port)
        out = hmp(mon, "hostfwd_add %s %s" % (self.srv.hostfwd_netdev, rule))
        if out:
            raise OSError("hostfwd_add %s: %s" % (rule, out))
        self.fwd = "tcp:127.0.0.1:%d" % h
        self.log("hostfwd %s %s" % (self.srv.hostfwd_netdev, rule))
        return socket.create_connection(("127.0.0.1", h), 30)

    def drop_fwd(self):
        if self.fwd:
            try:
                out = hmp(self.srv.hostfwd_mon, "hostfwd_remove %s %s" % (self.srv.hostfwd_netdev, self.fwd))
                self.log("hostfwd_remove %s: %s" % (self.fwd, out or "ok"))
            except OSError as e:
                self.log("hostfwd_remove %s: %s" % (self.fwd, e))
            self.fwd = None

    def log(self, line):
        self.srv.log("%s:%d %s" % (self.peer[0], self.peer[1], line))

    def transfer(self, op, path, vpath, mode):
        try:
            f = open(path, mode)
        except OSError as e:
            self.reply("550 %s" % e.strerror)
            return
        crc, sha, n = 0, hashlib.sha256(), 0
        ok = True
        try:
            d = self.data_conn()
        except OSError as e:
            d = None
            self.log("data connection failed: %s" % e)
        if d is None:
            f.close()
            self.drop_fwd()
            self.reply("425 Cannot open the data connection")
            return
        self.reply("150 Opening BINARY mode data connection for %s" % vpath)
        t0 = time.monotonic()
        try:
            with d, f:
                # Windows 98 in the VM can stop reading for minutes while
                # its disk cache writes back (docs/testing.md "The network suite")
                d.settimeout(600)
                if op == "RETR":
                    while True:
                        b = f.read(262144)
                        if not b:
                            break
                        d.sendall(b)
                        crc = zlib.crc32(b, crc)
                        sha.update(b)
                        n += len(b)
                    d.shutdown(socket.SHUT_WR)
                else:
                    while True:
                        b = d.recv(262144)
                        if not b:
                            break
                        f.write(b)
                        crc = zlib.crc32(b, crc)
                        sha.update(b)
                        n += len(b)
        except OSError as e:
            ok = False
            self.reply("426 Connection closed; transfer aborted (%s)" % e)
        self.drop_fwd()
        secs = time.monotonic() - t0
        self.log("xfer op=%s path=%s bytes=%d secs=%.3f crc32=%08X sha256=%s result=%s"
                 % (op, vpath, n, secs, crc, sha.hexdigest(), "ok" if ok else "aborted"))
        if ok:
            self.reply("226 Transfer complete")

    def listing(self, path, names_only):
        if path is None or not path.exists():
            self.reply("550 No such file or directory")
            return
        entries = sorted(path.iterdir()) if path.is_dir() else [path]
        lines = []
        for e in entries:
            if names_only:
                lines.append(e.name)
                continue
            st = e.stat()
            t = time.strftime("%b %d %H:%M", time.localtime(st.st_mtime))
            lines.append("%s 1 owner group %12d %s %s"
                         % ("drwxr-xr-x" if e.is_dir() else "-rw-r--r--", st.st_size, t, e.name))
        try:
            d = self.data_conn()
        except OSError as e:
            d = None
            self.log("data connection failed: %s" % e)
        if d is None:
            self.drop_fwd()
            self.reply("425 Cannot open the data connection")
            return
        self.reply("150 Here comes the listing")
        with d:
            d.sendall("".join(l + "\r\n" for l in lines).encode("latin-1"))
        self.drop_fwd()
        self.reply("226 Directory send OK")

    def run(self):
        self.reply("220 W98E1KE test ftpd")
        while True:
            line = self.rf.readline(1024)
            if not line:
                break
            line = line.decode("latin-1").rstrip("\r\n")
            cmd, _, arg = line.partition(" ")
            cmd = cmd.upper()
            self.log("cmd %s" % (line if cmd != "PASS" else "PASS ***"))
            if cmd == "USER":
                self.reply("331 Any password will do")
            elif cmd == "PASS":
                self.reply("230 Logged in")
            elif cmd == "SYST":
                self.reply("215 UNIX Type: L8")
            elif cmd in ("TYPE", "MODE", "STRU", "ALLO"):
                self.reply("200 OK")
            elif cmd in ("NOOP",):
                self.reply("200 OK")
            elif cmd == "FEAT":
                self.reply("211-Features:")
                self.reply(" SIZE")
                self.reply(" PASV")
                self.reply("211 End")
            elif cmd == "OPTS":
                self.reply("200 OK")
            elif cmd in ("PWD", "XPWD"):
                self.reply('257 "%s" is the current directory' % self.cwd)
            elif cmd in ("CWD", "XCWD", "CDUP", "XCUP"):
                p, v = self.real(".." if cmd in ("CDUP", "XCUP") else arg)
                if p is not None and p.is_dir():
                    self.cwd = v
                    self.reply("250 OK")
                else:
                    self.reply("550 No such directory")
            elif cmd == "PORT":
                try:
                    n = [int(x) for x in arg.split(",")]
                    if len(n) != 6 or not all(0 <= x < 256 for x in n):
                        raise ValueError
                    self.port_target = n[4] * 256 + n[5]
                    self.port_addr = "%d.%d.%d.%d" % tuple(n[:4])
                    self.reply("200 PORT command successful")
                except (ValueError, IndexError):
                    self.reply("501 Bad PORT")
            elif cmd == "PASV":
                s = None
                for p in range(self.srv.pasv[0], self.srv.pasv[1] + 1):
                    s = socket.socket()
                    # a port whose last data connection is in TIME-WAIT
                    # (the probes of services.sh status) is free to reuse
                    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    try:
                        s.bind((self.srv.bind, p))
                        s.listen(1)
                        break
                    except OSError:
                        s.close()
                        s = None
                if s is None:
                    self.reply("421 No passive port free")
                    continue
                self.pasv_sock = s
                a = self.srv.pasv_addr.split(".")
                self.reply("227 Entering Passive Mode (%s,%d,%d)" % (",".join(a), p >> 8, p & 255))
            elif cmd in ("LIST", "NLST"):
                args = [a for a in arg.split() if not a.startswith("-")]
                p, _ = self.real(args[0] if args else ".")
                self.listing(p, cmd == "NLST")
            elif cmd == "RETR":
                p, v = self.real(arg)
                if p is None or not p.is_file():
                    self.reply("550 No such file")
                else:
                    self.transfer("RETR", p, v, "rb")
            elif cmd in ("STOR", "APPE"):
                p, v = self.real(arg)
                if p is None:
                    self.reply("553 Not allowed")
                else:
                    self.transfer("STOR", p, v, "wb" if cmd == "STOR" else "ab")
            elif cmd == "SIZE":
                p, _ = self.real(arg)
                if p is not None and p.is_file():
                    self.reply("213 %d" % p.stat().st_size)
                else:
                    self.reply("550 No such file")
            elif cmd == "DELE":
                p, _ = self.real(arg)
                try:
                    p.unlink()
                    self.reply("250 Deleted")
                except (OSError, AttributeError):
                    self.reply("550 Cannot delete")
            elif cmd in ("MKD", "XMKD"):
                p, v = self.real(arg)
                try:
                    p.mkdir()
                    self.reply('257 "%s" created' % v)
                except (OSError, AttributeError):
                    self.reply("550 Cannot create")
            elif cmd in ("RMD", "XRMD"):
                p, _ = self.real(arg)
                try:
                    p.rmdir()
                    self.reply("250 Removed")
                except (OSError, AttributeError):
                    self.reply("550 Cannot remove")
            elif cmd == "QUIT":
                self.reply("221 Bye")
                break
            else:
                self.reply("502 Command not implemented")
        self.conn.close()


class Server:
    def __init__(self, args):
        self.root = Path(args.root).resolve()
        self.bind = args.bind
        self.pasv_addr = args.pasv_addr
        lo, _, hi = args.pasv_ports.partition("-")
        self.pasv = (int(lo), int(hi or lo))
        self.logfile = args.log
        self.hostfwd_mon = args.hostfwd_mon
        self.hostfwd_netdev = args.hostfwd_netdev

    def log(self, line):
        line = "%s %s" % (time.strftime("%Y-%m-%dT%H:%M:%S"), line)
        with LOCK:
            print(line, flush=True)
            if self.logfile:
                with open(self.logfile, "a") as f:
                    f.write(line + "\n")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=13021)
    ap.add_argument("--pasv-addr", default="10.0.3.2")
    ap.add_argument("--pasv-ports", default="13050-13053")
    ap.add_argument("--log")
    ap.add_argument("--hostfwd-mon", help="QEMU's HMP monitor socket: forward active-mode data connections")
    ap.add_argument("--hostfwd-netdev", default="dut", help="the netdev id for hostfwd_add")
    args = ap.parse_args(argv[1:])
    srv = Server(args)
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind((args.bind, args.port))
    ls.listen(8)
    srv.log("ftpd root=%s on %s:%d pasv=%s:%s" % (srv.root, args.bind, args.port,
                                                  args.pasv_addr, args.pasv_ports))

    def client(c, a):
        try:
            Session(srv, c, a).run()
        except OSError as e:
            srv.log("%s:%d error %s" % (a[0], a[1], e))
            c.close()

    try:
        while True:
            c, a = ls.accept()
            threading.Thread(target=client, args=(c, a), daemon=True).start()
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
