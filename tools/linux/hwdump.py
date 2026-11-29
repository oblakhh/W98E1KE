#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""hwdump.py - the read-only parts of hwdump.sh (tools/README.md).

  hwdump.py mmio --dev BDF [--bar0 FILE --bar1 FILE]
      the safe registers of an 82579's BAR0 and its flash registers in BAR1,
      through /sys/bus/pci/devices/BDF/resource0 and resource1 mapped
      read-only; --bar0/--bar1 read files instead (tests)
  hwdump.py pir [--image FILE] [--slot 0x19]
      the BIOS's PCI IRQ routing table ($PIR) in 0xF0000-0xFFFFF of
      /dev/mem, every entry decoded, the device --slot marked
  hwdump.py lpc [--config FILE]
      the PCH's PIRQA-H routing registers (00:1f.0 configuration 0x60-0x63,
      0x68-0x6B)
  hwdump.py acpi [--dir DIR]
      which ACPI tables have a _PRT method and the address 0x0019FFFF
  hwdump.py mii --iface IF
      the PHY registers Linux e1000e answers through SIOCGMIIREG
  hwdump.py selftest
      the decoders against synthetic data

Nothing here writes to hardware: files are opened read-only and BARs are
mapped with PROT_READ only. Registers that change when read (ICR, the
statistics counters) are not in the lists. Standard library only; run with
python3 -I.
"""
import argparse
import fcntl
import mmap
import os
import socket
import struct
import sys
import tempfile

SYS_PCI = "/sys/bus/pci/devices"

# BAR0 registers that may be read at any time without a side effect
# (core/regs.h, docs/hw/pch2.md section 15.1). Not here: ICR (0xC0, read
# clears), ICS and IMC (write only), MDIC and KMRNCTRLSTA (indirect access
# that would race the driver), the statistics counters 0x4000-0x40FF (read
# clears), FDATA (flash data).
BAR0_REGS = [
    (0x00000, "CTRL"), (0x00008, "STATUS"), (0x0000C, "STRAP"), (0x00010, "EECD"),
    (0x00018, "CTRL_EXT"), (0x00024, "FEXTNVM4"), (0x00028, "FEXTNVM"),
    (0x0003C, "FEXTNVM3"), (0x00030, "FCT"), (0x0002C, "FCAH"), (0x00038, "VET"),
    (0x000C4, "ITR"), (0x000D0, "IMS"), (0x000E0, "IAM"), (0x000FC, "LPIC"),
    (0x00100, "RCTL"), (0x00170, "FCTTV"), (0x00400, "TCTL"), (0x00410, "TIPG"),
    (0x00E00, "LEDCTL"), (0x00F00, "EXTCNF_CTRL"), (0x00F08, "EXTCNF_SIZE"),
    (0x00F10, "PHY_CTRL"), (0x01000, "PBA"), (0x01008, "PBS"),
    (0x02160, "FCRTL"), (0x02168, "FCRTH"),
    (0x02800, "RDBAL0"), (0x02804, "RDBAH0"), (0x02808, "RDLEN0"), (0x02810, "RDH0"),
    (0x02818, "RDT0"), (0x02820, "RDTR"), (0x02828, "RXDCTL0"), (0x0282C, "RADV"),
    (0x03004, "KABGTXD"),
    (0x03800, "TDBAL0"), (0x03804, "TDBAH0"), (0x03808, "TDLEN0"), (0x03810, "TDH0"),
    (0x03818, "TDT0"), (0x03820, "TIDV"), (0x03828, "TXDCTL0"), (0x0382C, "TADV"),
    (0x03840, "TARC0"), (0x03928, "TXDCTL1"), (0x03940, "TARC1"),
    (0x05000, "RXCSUM"), (0x05008, "RFCTL"),
] + [(0x05400 + 8 * n + k, "%s%d" % (("RAL", "RAH")[k // 4], n))
     for n in range(7) for k in (0, 4)] + \
    [(0x05438 + 8 * n + k, "%s%d" % (("SHRAL", "SHRAH")[k // 4], n))
     for n in range(4) for k in (0, 4)] + [
    (0x05800, "WUC"), (0x05808, "WUFC"), (0x05820, "MANC"), (0x05B00, "GCR"),
    (0x05B54, "FWSM"), (0x05F04, "FFLT_DBG"), (0x05F40, "FCRTV_PCH"),
] + [(0x05200 + 4 * n, "MTA%d" % n) for n in range(32)]

# BAR1: the PCH's GbE flash registers (docs/hw/pch2.md sections 6 and 15.2;
# the 7 Series PCH datasheet's "Gigabit LAN flash" registers). The driver
# uses GFPREG and HSFSTS; FRAP, FREG0-4 and FPR0-1 show the platform's flash
# regions and protections. Width 2 = a 16-bit read.
BAR1_REGS = [
    (0x00, 4, "GFPREG"), (0x04, 2, "HSFSTS"), (0x06, 2, "HSFCTL"), (0x08, 4, "FADDR"),
    (0x50, 4, "FRAP"), (0x54, 4, "FREG0"), (0x58, 4, "FREG1"), (0x5C, 4, "FREG2"),
    (0x60, 4, "FREG3"), (0x64, 4, "FREG4"), (0x74, 4, "FPR0"), (0x78, 4, "FPR1"),
]

PCH2_IDS = {(0x8086, 0x1502): "82579LM", (0x8086, 0x1503): "82579V"}


class Bar:
    """a BAR (or a file standing in for one) mapped read-only"""

    def __init__(self, path):
        self.f = open(path, "rb")
        size = os.fstat(self.f.fileno()).st_size
        self.mm = mmap.mmap(self.f.fileno(), size, mmap.MAP_SHARED, mmap.PROT_READ)
        self.size = size
        self.mv = memoryview(self.mm)

    def rd(self, off, width):
        # one aligned load of the given width (memoryview's unpack of 'I'
        # or 'H' is a single fixed-size copy)
        if width == 4:
            return self.mv[off:off + 4].cast("I")[0]
        return self.mv[off:off + 2].cast("H")[0]

    def close(self):
        self.mv.release()
        self.mm.close()
        self.f.close()


def sysfs(dev, name):
    with open(os.path.join(SYS_PCI, dev, name)) as f:
        return f.read().strip()


def cmd_mmio(a):
    out = []
    if a.bar0:
        bar0, bar1 = a.bar0, a.bar1
    else:
        dev = a.dev
        vid, did = int(sysfs(dev, "vendor"), 16), int(sysfs(dev, "device"), 16)
        if (vid, did) not in PCH2_IDS:
            print("mmio: %s is %04x:%04x, not an 82579: its registers are not read "
                  "(the list is the 82579's)" % (dev, vid, did))
            return 0
        drv = os.path.join(SYS_PCI, dev, "driver")
        print("mmio: %s %04x:%04x (%s), driver %s, power state %s" % (
            dev, vid, did, PCH2_IDS[(vid, did)],
            os.path.basename(os.readlink(drv)) if os.path.exists(drv) else "none",
            sysfs(dev, "power_state") if os.path.exists(os.path.join(SYS_PCI, dev, "power_state"))
            else "?"))
        cmd = struct.unpack("<H", open(os.path.join(SYS_PCI, dev, "config"), "rb").read()[4:6])[0]
        if not cmd & 2:
            print("mmio: memory space is off in the command register (%04x); nothing read" % cmd)
            return 1
        bar0 = os.path.join(SYS_PCI, dev, "resource0")
        bar1 = os.path.join(SYS_PCI, dev, "resource1")
    rc = 0
    for name, path, regs in (("BAR0", bar0, [(o, 4, n) for o, n in BAR0_REGS]),
                             ("BAR1", bar1, BAR1_REGS)):
        if not path:
            continue
        try:
            b = Bar(path)
        except OSError as e:
            print("mmio: %s (%s) not mapped: %s" % (name, path, e))
            if e.errno == 22:
                print("mmio:   EINVAL: a driver holds the range exclusively (Linux e1000e "
                      "does); boot with iomem=relaxed, or dump before e1000e loads")
            elif e.errno == 1:
                print("mmio:   EPERM: kernel lockdown (Secure Boot) or not root")
            rc = 1
            continue
        print("mmio: %s %s, %d bytes" % (name, path, b.size))
        for off, width, rname in sorted(regs):
            if off + width > b.size:
                continue
            v = b.rd(off, width)
            out.append((name, off, rname, v))
            print("%s %05x %-12s %0*x" % (name, off, rname, 2 * width, v))
        b.close()
    if out and all(v in (0xFFFFFFFF, 0xFFFF) for _n, _o, _r, v in out):
        print("mmio: every register reads all ones: the device is in D3 or gone")
    return rc


# ---- $PIR -----------------------------------------------------------------

def intel_link(v):
    """the link value of an Intel ICH/PCH router: PIRQA-D 0x60-0x63, E-H 0x68-0x6B"""
    if 0x60 <= v <= 0x63:
        return "PIRQ%s" % "ABCD"[v - 0x60]
    if 0x68 <= v <= 0x6B:
        return "PIRQ%s" % "EFGH"[v - 0x68]
    return "?"


def irqs(bitmap):
    return ",".join(str(i) for i in range(16) if bitmap >> i & 1) or "-"


def find_pir(img, base=0xF0000):
    for off in range(0, len(img) - 32, 16):
        if img[off:off + 4] != b"$PIR":
            continue
        ver, size = struct.unpack_from("<HH", img, off + 4)
        if size < 32 or (size - 32) % 16 or off + size > len(img):
            continue
        if sum(img[off:off + size]) & 0xFF:
            continue
        return off, base + off
    return None, None


def decode_pir(img, slot, base=0xF0000):
    """returns (lines, the entries for the slot)"""
    off, addr = find_pir(img, base)
    if off is None:
        return ["pir: no $PIR table with a valid checksum in %05x-%05x" %
                (base, base + len(img) - 1)], []
    ver, size, rbus, rdevfn, excl, rvid, rdid, mini = struct.unpack_from(
        "<HHBBHHHI", img, off + 4)
    lines = ["pir: $PIR at %05x, version %d.%d, %d bytes, %d entries" % (
        addr, ver >> 8, ver & 0xFF, size, (size - 32) // 16),
        "pir: router %02x:%02x.%d, compatible %04x:%04x, exclusive PCI IRQs %s, "
        "miniport data %08x" % (rbus, rdevfn >> 3, rdevfn & 7, rvid, rdid, irqs(excl), mini)]
    hits = []
    for i in range((size - 32) // 16):
        e = img[off + 32 + 16 * i:off + 48 + 16 * i]
        bus, devfn = e[0], e[1]
        pins = []
        for p in range(4):
            link, bm = struct.unpack_from("<BH", e, 2 + 3 * p)
            pins.append((link, bm))
        txt = "  ".join("INT%s %02x %-5s %s" % ("ABCD"[p], l, intel_link(l) if l else "-",
                                                  irqs(b) if l else "")
                        for p, (l, b) in enumerate(pins))
        mark = ""
        if bus == 0 and devfn >> 3 == slot:
            mark = "   <== device %02x" % slot
            hits.append((bus, devfn, pins, e[14]))
        lines.append("pir: %02x:%02x slot %d  %s%s" % (bus, devfn >> 3, e[14], txt, mark))
    if not hits:
        lines.append("pir: NO entry for bus 0 device %02x: Windows 98 may assign it no IRQ" % slot)
    return lines, hits


def cmd_pir(a):
    slot = int(a.slot, 0)
    try:
        if a.image:
            img = open(a.image, "rb").read()[-0x10000:]
        else:
            with open("/dev/mem", "rb") as f:
                f.seek(0xF0000)
                img = f.read(0x10000)
    except OSError as e:
        print("pir: cannot read %s: %s (needs root; a locked-down kernel refuses /dev/mem)" % (
            a.image or "/dev/mem", e))
        return 1
    lines, _hits = decode_pir(img, slot)
    print("\n".join(lines))
    return 0


# ---- the PCH's PIRQ routing registers -------------------------------------

def decode_lpc(cfg):
    if len(cfg) < 0x6C:
        return ["lpc: configuration space of %d bytes; 0x60-0x6B need root" % len(cfg)]
    lines = ["lpc: %04x:%04x PIRQ routing (bit 7 set: not routed to an ISA IRQ)" %
             struct.unpack_from("<HH", cfg, 0)]
    for i, reg in enumerate(list(range(0x60, 0x64)) + list(range(0x68, 0x6C))):
        v = cfg[reg]
        lines.append("lpc: PIRQ%s_ROUT (%02x) = %02x  %s" % (
            "ABCDEFGH"[i], reg, v, "disabled" if v & 0x80 else "IRQ %d" % (v & 0x0F)))
    return lines


def cmd_lpc(a):
    path = a.config or os.path.join(SYS_PCI, "0000:00:1f.0", "config")
    try:
        cfg = open(path, "rb").read()
    except OSError as e:
        print("lpc: %s: %s" % (path, e))
        return 1
    print("\n".join(decode_lpc(cfg)))
    return 0


# ---- ACPI --------------------------------------------------------------------

# 0x0019FFFF as AML's DWordConst (0x0C, little-endian): the address of
# device 0x19, any function, in a _PRT package
PRT_ADDR_19 = b"\x0c\xff\xff\x19\x00"


def scan_acpi(tables):
    lines = []
    for name, data in tables:
        n_prt = data.count(b"_PRT")
        n_19 = data.count(PRT_ADDR_19)
        if n_prt or n_19:
            lines.append("acpi: %-8s %6d bytes: _PRT %d times, address 0x0019FFFF %d times" % (
                name, len(data), n_prt, n_19))
    if not lines:
        lines.append("acpi: no table names _PRT")
    return lines


def cmd_acpi(a):
    d = a.dir
    tables = []
    try:
        for root, _dirs, files in os.walk(d):
            for f in sorted(files):
                p = os.path.join(root, f)
                if f.startswith(("DSDT", "SSDT")):
                    tables.append((os.path.relpath(p, d), open(p, "rb").read()))
    except OSError as e:
        print("acpi: %s: %s (needs root)" % (d, e))
        return 1
    if not tables:
        print("acpi: no DSDT or SSDT readable under %s (needs root)" % d)
        return 1
    print("\n".join(scan_acpi(tables)))
    print("acpi: Linux uses _PRT in APIC mode; Windows 98 without ACPI uses $PIR "
          "(the pir lines)")
    return 0


# ---- MII through the driver ---------------------------------------------------

SIOCGMIIPHY, SIOCGMIIREG = 0x8947, 0x8948
MII_NAMES = {0: "BMCR", 1: "BMSR", 2: "PHYSID1", 3: "PHYSID2", 4: "ADVERTISE", 5: "LPA",
             6: "EXPANSION", 9: "CTRL1000", 10: "STAT1000", 15: "ESTATUS"}


def cmd_mii(a):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    name = a.iface.encode()[:15].ljust(16, b"\0")
    try:
        r = fcntl.ioctl(s, SIOCGMIIPHY, name + b"\0" * 24)
    except OSError as e:
        print("mii: %s: SIOCGMIIPHY: %s" % (a.iface, e))
        return 1
    phy = struct.unpack_from("<H", r, 16)[0]
    print("mii: %s PHY address %d (values as the driver answers them, e1000e from its "
          "own reads)" % (a.iface, phy))
    for reg, rname in sorted(MII_NAMES.items()):
        req = name + struct.pack("<HHHH", phy, reg, 0, 0) + b"\0" * 16
        try:
            r = fcntl.ioctl(s, SIOCGMIIREG, req)
            print("mii: %2d %-10s %04x" % (reg, rname, struct.unpack_from("<H", r, 22)[0]))
        except OSError as e:
            print("mii: %2d %-10s (%s)" % (reg, rname, e))
    return 0


# ---- self-test ------------------------------------------------------------------

def selftest():
    fails = 0

    def check(what, ok):
        nonlocal fails
        print("selftest: %-50s %s" % (what, "ok" if ok else "FAIL"))
        fails += not ok

    # a $PIR at 0xFDF40 with three entries; device 0x19 on PIRQE
    ents = [
        bytes([0, 0x1F << 3, 0x60, 0xF8, 0xDE, 0x63, 0xF8, 0xDE, 0x62, 0xF8, 0xDE, 0x61, 0xF8,
               0xDE, 0, 0]),
        bytes([0, 0x19 << 3, 0x68, 0xF8, 0xDE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]),
        bytes([5, 0, 0x6A, 0xF8, 0xDE, 0x6B, 0xF8, 0xDE, 0x68, 0xF8, 0xDE, 0x69, 0xF8, 0xDE, 1,
               0]),
    ]
    hdr = bytearray(b"$PIR" + struct.pack("<HHBBHHHI", 0x0100, 32 + 16 * len(ents), 0, 0x1F << 3,
                                          0, 0x8086, 0x122E, 0) + bytes(11) + b"\0")
    tab = hdr + b"".join(ents)
    tab[31] = (-sum(tab)) & 0xFF
    img = bytearray(0x10000)
    img[0xDF40:0xDF40 + len(tab)] = tab
    lines, hits = decode_pir(bytes(img), 0x19)
    check("$PIR found at fdf40", "$PIR at fdf40" in lines[0])
    check("device 19 on PIRQE, IRQs 3-7,9-12,14,15", len(hits) == 1 and hits[0][2][0][0] == 0x68
          and irqs(hits[0][2][0][1]) == "3,4,5,6,7,9,10,11,12,14,15")
    img[0xDF40 + 20] ^= 1
    lines, _ = decode_pir(bytes(img), 0x19)
    check("a bad checksum is no table", "no $PIR" in lines[0])
    lines, hits = decode_pir(bytes(0x10000), 0x19)
    check("an empty segment has none", not hits)

    cfg = bytearray(256)
    cfg[0:4] = struct.pack("<HH", 0x8086, 0x1E47)
    cfg[0x60:0x64] = bytes([0x0B, 0x0A, 0x80, 0x05])
    cfg[0x68:0x6C] = bytes([0x0B, 0x80, 0x80, 0x0A])
    lines = decode_lpc(bytes(cfg))
    check("PIRQE routed to IRQ 11", "PIRQE_ROUT (68) = 0b  IRQ 11" in lines[5])
    check("PIRQC disabled", "disabled" in lines[3])
    check("64 bytes of config space are reported", "need root" in decode_lpc(bytes(64))[0])

    lines = scan_acpi([("DSDT", b"xx_PRTyy" + PRT_ADDR_19 + b"zz"), ("SSDT1", b"nothing")])
    check("_PRT and 0x0019FFFF found in the DSDT only", len(lines) == 1 and
          lines[0].startswith("acpi: DSDT") and
          lines[0].endswith("_PRT 1 times, address 0x0019FFFF 1 times"))

    with tempfile.TemporaryDirectory() as t:
        b0, b1 = os.path.join(t, "bar0"), os.path.join(t, "bar1")
        with open(b0, "wb") as f:
            data = bytearray(0x20000)
            struct.pack_into("<I", data, 0x5B54, 0x00008040)
            struct.pack_into("<I", data, 0x8, 0x80080783)
            f.write(data)
        with open(b1, "wb") as f:
            data = bytearray(0x1000)
            struct.pack_into("<IH", data, 0, 0x00020001, 0x4000)
            f.write(data)
        bar = Bar(b0)
        check("BAR0 FWSM read as 32 bits", bar.rd(0x5B54, 4) == 0x8040)
        bar.close()
        bar = Bar(b1)
        check("BAR1 HSFSTS read as 16 bits", bar.rd(4, 2) == 0x4000)
        bar.close()
        names = [n for _o, n in BAR0_REGS]
        check("no clear-on-read register in the BAR0 list",
              "ICR" not in names and not any(0x4000 <= o < 0x4100 for o, _n in BAR0_REGS))
    print("selftest: %s" % ("all ok" if not fails else "%d FAILED" % fails))
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("mmio")
    p.add_argument("--dev", default="0000:00:19.0")
    p.add_argument("--bar0")
    p.add_argument("--bar1")
    p = sub.add_parser("pir")
    p.add_argument("--image")
    p.add_argument("--slot", default="0x19")
    p = sub.add_parser("lpc")
    p.add_argument("--config")
    p = sub.add_parser("acpi")
    p.add_argument("--dir", default="/sys/firmware/acpi/tables")
    p = sub.add_parser("mii")
    p.add_argument("--iface", required=True)
    sub.add_parser("selftest")
    a = ap.parse_args()
    if a.cmd == "selftest":
        return selftest()
    return {"mmio": cmd_mmio, "pir": cmd_pir, "lpc": cmd_lpc, "acpi": cmd_acpi,
            "mii": cmd_mii}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
