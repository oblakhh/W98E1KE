#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""vmctl.py - drive the Windows 98 VM headless through QEMU's HMP monitor socket.

    vmctl.py [--sock PATH] shot OUT.png        screendump of the guest screen (PNG)
    vmctl.py [--sock PATH] keys KEY...         sendkey each KEY (QEMU names: ret, esc,
                                               tab, up, down, f8, ctrl-alt-delete, a, ...)
    vmctl.py [--sock PATH] type TEXT           type TEXT (letters, digits, common symbols;
                                               '\\n' = Enter, '\\t' = Tab, other
                                               backslashes as written)
    vmctl.py [--sock PATH] hmp COMMAND...      any monitor command, prints the reply
    vmctl.py [--sock PATH] wait-quit [SECS]    wait until QEMU has exited (socket gone)
    vmctl.py [--sock PATH] click X Y [move]    left click at screen pixel (X, Y) with the
                                               PS/2 mouse ("move": only move there)

click: QEMU's mouse_move is relative, so the pointer is first pushed into
the top-left corner and then moved in steps of 5 mickeys, below Windows'
acceleration threshold (1:1). run-win98.sh adds no USB tablet, so the PS/2
mouse is QEMU's active mouse.

The socket is vm.conf's MON, $VM_DIR/mon.sock with VM_DIR defaulting to
~/win98-w98e1ke. Keep each connection short (under 30 s): QEMU serves one
monitor client at a time. A screendump shows the emulated standard VGA.
"""
import os
import socket
import sys
import time

DEFAULT_SOCK = os.path.join(os.environ.get("VM_DIR") or os.path.expanduser("~/win98-w98e1ke"), "mon.sock")   # vm.conf MON

# characters -> QEMU sendkey names (US layout, which QEMU's sendkey assumes)
SHIFTED = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7', '*': '8',
           '(': '9', ')': '0', '_': 'minus', '+': 'equal', '{': 'bracket_left',
           '}': 'bracket_right', '|': 'backslash', ':': 'semicolon', '"': 'apostrophe',
           '<': 'comma', '>': 'dot', '?': 'slash', '~': 'grave_accent'}
PLAIN = {' ': 'spc', '-': 'minus', '=': 'equal', '[': 'bracket_left', ']': 'bracket_right',
         '\\': 'backslash', ';': 'semicolon', "'": 'apostrophe', ',': 'comma', '.': 'dot',
         '/': 'slash', '`': 'grave_accent', '\n': 'ret', '\t': 'tab'}


def unescape(text):
    """'\\n' -> Enter, '\\t' -> Tab, '\\\\' -> one backslash; any other backslash
    stays as it is, so Windows paths type as written (D:\\RCAGENT)."""
    out, i = [], 0
    while i < len(text):
        two = text[i:i + 2]
        if two in ("\\n", "\\t", "\\\\"):
            out.append({"\\n": "\n", "\\t": "\t", "\\\\": "\\"}[two])
            i += 2
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def keyname(ch):
    if ch.isascii() and (ch.isdigit() or ch.islower()):
        return ch
    if ch.isascii() and ch.isupper():
        return "shift-" + ch.lower()
    if ch in PLAIN:
        return PLAIN[ch]
    if ch in SHIFTED:
        return "shift-" + SHIFTED[ch]
    raise ValueError(f"no sendkey name for {ch!r}")


class Monitor:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(path)
        self.s.settimeout(30)
        self._read_prompt()

    def _read_prompt(self):
        buf = b""
        while not buf.endswith(b"(qemu) "):
            chunk = self.s.recv(4096)
            if not chunk:
                raise ConnectionError("monitor closed")
            buf += chunk
        return buf

    def cmd(self, line):
        self.s.sendall(line.encode() + b"\n")
        out = self._read_prompt().decode(errors="replace")
        # HMP echoes the command (with terminal escapes); keep the reply lines only
        lines = [l for l in out.replace("\r", "").split("\n")[1:] if not l.startswith("(qemu)")]
        return "\n".join(lines).strip()


def main(argv):
    sock = DEFAULT_SOCK
    if len(argv) > 2 and argv[1] == "--sock":
        sock = argv[2]
        argv = [argv[0]] + argv[3:]
    if len(argv) < 2:
        sys.stderr.write(__doc__)
        return 2
    op, args = argv[1], argv[2:]
    if op == "wait-quit":
        limit = float(args[0]) if args else 600
        t0 = time.time()
        while os.path.exists(sock) and time.time() - t0 < limit:
            try:
                Monitor(sock).s.close()
            except OSError:
                break
            time.sleep(2)
        return 0
    m = Monitor(sock)
    if op == "shot":
        out = os.path.abspath(args[0])
        r = m.cmd(f"screendump {out} -f png")
        if r:
            print(r)
        return 0 if os.path.exists(out) else 1
    if op == "keys":
        for k in args:
            r = m.cmd(f"sendkey {k}")
            if r:
                print(r)
            time.sleep(0.15)
        return 0
    if op == "type":
        for ch in unescape(" ".join(args)):
            m.cmd(f"sendkey {keyname(ch)}")
            time.sleep(0.08)
        return 0
    if op == "click":
        x, y = int(args[0]), int(args[1])
        for _ in range(60):
            m.cmd("mouse_move -40 -40")
            time.sleep(0.01)
        cx = cy = 0
        while cx < x or cy < y:
            dx, dy = min(5, x - cx), min(5, y - cy)
            m.cmd(f"mouse_move {dx} {dy}")
            time.sleep(0.02)            # one PS/2 packet at a time: merged ones are accelerated
            cx += dx
            cy += dy
        if args[2:3] != ["move"]:
            m.cmd("mouse_button 1")
            time.sleep(0.1)
            m.cmd("mouse_button 0")
        return 0
    if op == "hmp":
        try:
            print(m.cmd(" ".join(args)))
        except ConnectionError:
            if args[:1] != ["quit"]:
                raise          # quit closes the monitor before it answers
        return 0
    sys.stderr.write(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
