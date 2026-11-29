#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""svcprobe.py - check from the host that a test-network service answers.

  svcprobe.py smb PORT       NetBIOS session request and an SMB1 NEGOTIATE
                             offering Windows 98's dialects; ok when the
                             server picks "NT LM 0.12"
  svcprobe.py ftp PORT       log in, PASV and PORT (active) listings, STOR and
                             RETR of 64 KiB, compared, then DELE
  svcprobe.py http PORT      GET / is 200 and has a <title>
  svcprobe.py nettest PORT   one TCP up and down of 1 MiB and 10 UDP echoes

A third argument, an address, probes there instead of 127.0.0.1 (the
services bound to a LAN interface, tools/vm/services.sh). One line
"svcprobe NAME result=ok|fail ..." each; exit 0 when ok.
Used by tools/vm/services.sh status and tools/linux/selftest.sh.
Standard library only; run with python3 -I.
"""
import ftplib
import io
import os
import socket
import struct
import sys
import urllib.request

HOST = "127.0.0.1"


def nbname(name):
    n = name.ljust(15)[:15] + " "
    return b"\x20" + b"".join(bytes([0x41 + (c >> 4), 0x41 + (c & 15)]) for c in n.encode()) + b"\0"


def smb(port):
    dialects = [b"PC NETWORK PROGRAM 1.0", b"LANMAN1.0", b"Windows for Workgroups 3.1a",
                b"LM1.2X002", b"LANMAN2.1", b"NT LM 0.12"]
    with socket.create_connection((HOST, port), 5) as s:
        body = nbname("*SMBSERVER") + nbname("SVCPROBE")
        s.sendall(struct.pack(">BBH", 0x81, 0, len(body)) + body)
        r = s.recv(4)
        if not r or r[0] != 0x82:
            return "session=%s" % (r.hex() if r else "closed"), False
        d = b"".join(b"\x02" + x + b"\0" for x in dialects)
        hdr = (b"\xffSMB\x72" + b"\0" * 4 + b"\x18" + struct.pack("<H", 0xC853) + b"\0" * 12
               + struct.pack("<HHHH", 0, 0xFEFF, 0, 1))
        msg = hdr + b"\0" + struct.pack("<H", len(d)) + d
        s.sendall(struct.pack(">I", len(msg)) + msg)
        r = b""
        while len(r) < 4 + 37:
            x = s.recv(4096)
            if not x:
                break
            r += x
    smbr = r[4:]
    status = struct.unpack_from("<I", smbr, 5)[0]
    idx = struct.unpack_from("<H", smbr, 33)[0]
    name = dialects[idx].decode() if idx < len(dialects) else "none"
    return "dialect=%s status=%08x" % (name.replace(" ", "_"), status), name == "NT LM 0.12"


def ftp(port):
    data = os.urandom(65536)
    out = []
    ok = True
    for passive in (True, False):
        f = ftplib.FTP()
        f.connect(HOST, port, timeout=10)
        f.login("probe", "probe")
        f.set_pasv(passive)
        f.storbinary("STOR svcprobe.tmp", io.BytesIO(data))
        got = io.BytesIO()
        f.retrbinary("RETR svcprobe.tmp", got.write)
        names = f.nlst()
        f.delete("svcprobe.tmp")
        f.quit()
        good = got.getvalue() == data and "svcprobe.tmp" in names
        out.append("%s=%s" % ("pasv" if passive else "port", "ok" if good else "bad"))
        ok &= good
    return " ".join(out), ok


def http(port):
    with urllib.request.urlopen("http://%s:%d/" % (HOST, port), timeout=10) as r:
        body = r.read()
        return "status=%d bytes=%d" % (r.status, len(body)), r.status == 200 and b"<title>" in body.lower()


def nettest(port):
    here = os.path.dirname(os.path.abspath(__file__))
    import importlib.util
    spec = importlib.util.spec_from_file_location("nettest", os.path.join(here, "nettest.py"))
    nt = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(nt)
    res = []
    for mode in ("up", "down"):
        with socket.create_connection((HOST, port), 5) as s:
            n = 1 << 20
            s.sendall(b"NT1 %s %d\n" % (mode.encode(), n))
            if mode == "up":
                s.sendall((nt.PATTERN * 16)[:n])
                s.shutdown(socket.SHUT_WR)
                r = b""
                while True:
                    x = s.recv(256)
                    if not x:
                        break
                    r += x
                res.append(r.startswith(b"ok bytes=%d bad=0 " % n))
            else:
                got = b""
                while True:
                    x = s.recv(262144)
                    if not x:
                        break
                    got += x
                res.append(got == (nt.PATTERN * 16)[:n])
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.settimeout(2)
    echoed = 0
    for i in range(10):
        u.sendto(b"probe%d" % i, (HOST, port))
        try:
            echoed += u.recv(100) == b"probe%d" % i
        except socket.timeout:
            pass
    u.close()
    return "tcp_up=%s tcp_down=%s udp_echoed=%d" % (res[0], res[1], echoed), all(res) and echoed == 10


def main(argv):
    global HOST
    if len(argv) not in (3, 4) or argv[1] not in ("smb", "ftp", "http", "nettest"):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    name, port = argv[1], int(argv[2])
    if len(argv) == 4:
        HOST = argv[3]
    try:
        detail, ok = globals()[name](port)
    except (OSError, ftplib.Error, EOFError, struct.error) as e:
        detail, ok = "error=%s" % str(e).replace(" ", "_"), False
    print("svcprobe %s port=%d %s result=%s" % (name, port, detail, "ok" if ok else "fail"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
