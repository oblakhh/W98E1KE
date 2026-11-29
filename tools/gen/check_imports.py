#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""check_imports.py - audit W98E1KE.SYS against what Windows 98 SE loads.

  check_imports.py --exports LIST IMAGE    audit; one summary line, exit 0
  check_imports.py --list IMAGE            print the imports, "DLL NAME"

The audit (design direction 2, docs/toolchain.md "The image") fails on
  - an import from any DLL but NDIS.SYS, an import by ordinal, or a name
    that is not in LIST (tools/gen/exports/win98se/ndis.txt: the names
    Windows 98 SE's NDIS.VXD resolves, docs/windows98-ndis.md "Exports"); stdcall
    decorations (_Name@N) are stripped before the lookup;
  - a TLS directory, delay-load imports, a missing or empty base
    relocation table, the "relocations stripped" flag;
  - a header that is not a 32-bit x86 native-subsystem executable;
  - a section outside .text .rdata .data .idata .rsrc .reloc (no .bss,
    .tls, .CRT, .eh_frame, debug sections), or one both writable and
    executable;
  - an entry point outside .text, or a PE checksum that does not match
    (tools/gen/pe_checksum.py writes it).
Standard library only; run with python3 -I.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

ALLOWED_DLLS = {"ndis.sys"}
ALLOWED_SECTIONS = [".text", ".rdata", ".data", ".idata", ".rsrc", ".reloc"]

IMAGE_FILE_RELOCS_STRIPPED = 0x0001
IMAGE_FILE_EXECUTABLE_IMAGE = 0x0002
IMAGE_FILE_DLL = 0x2000
IMAGE_SUBSYSTEM_NATIVE = 1
SCN_EXECUTE = 0x20000000
SCN_WRITE = 0x80000000
DIR_IMPORT, DIR_BASERELOC, DIR_TLS, DIR_DELAY_IMPORT = 1, 5, 9, 13


class PEError(Exception):
    pass


class PE:
    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise PEError("not an MZ image")
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise PEError("no PE signature")
        (self.machine, nsec, _ts, _sym, _nsym, opt_size,
         self.characteristics) = struct.unpack_from("<HHIIIHH", data, pe + 4)
        opt = pe + 24
        self.magic = struct.unpack_from("<H", data, opt)[0]
        if self.magic != 0x10B:
            raise PEError("not a PE32 image (optional header magic %#x)" % self.magic)
        self.entry = struct.unpack_from("<I", data, opt + 16)[0]
        self.image_base = struct.unpack_from("<I", data, opt + 28)[0]
        self.checksum_offset = opt + 64
        self.checksum = struct.unpack_from("<I", data, opt + 64)[0]
        self.subsystem = struct.unpack_from("<H", data, opt + 68)[0]
        ndirs = struct.unpack_from("<I", data, opt + 92)[0]
        self.dirs = [struct.unpack_from("<II", data, opt + 96 + 8 * i)
                     for i in range(min(ndirs, 16))]
        self.dirs += [(0, 0)] * (16 - len(self.dirs))
        self.sections = []
        sec = opt + opt_size
        for i in range(nsec):
            name, vsize, va, rsize, rptr = struct.unpack_from("<8sIIII", data, sec + 40 * i)
            flags = struct.unpack_from("<I", data, sec + 40 * i + 36)[0]
            self.sections.append((name.rstrip(b"\0").decode("latin-1"), va, vsize,
                                  rptr, rsize, flags))

    def section_of(self, rva):
        for s in self.sections:
            if s[1] <= rva < s[1] + max(s[2], s[4]):
                return s
        return None

    def off(self, rva):
        s = self.section_of(rva)
        if s is None or rva - s[1] >= s[4]:
            raise PEError("RVA %#x is not backed by the file" % rva)
        return s[3] + rva - s[1]

    def cstr(self, rva):
        o = self.off(rva)
        return self.data[o:self.data.index(b"\0", o)].decode("latin-1")

    def imports(self):
        """[(dll, name or None, ordinal or None)]"""
        rva, size = self.dirs[DIR_IMPORT]
        out = []
        if not rva:
            return out
        o = self.off(rva)
        while True:
            ilt, _ts, _fwd, name_rva, iat = struct.unpack_from("<IIIII", self.data, o)
            if not (ilt or name_rva or iat):
                break
            dll = self.cstr(name_rva)
            t = self.off(ilt or iat)
            while True:
                v = struct.unpack_from("<I", self.data, t)[0]
                if not v:
                    break
                if v & 0x80000000:
                    out.append((dll, None, v & 0xFFFF))
                else:
                    out.append((dll, self.cstr(v + 2), None))
                t += 4
            o += 20
        return out


def pe_checksum(data, offset):
    total = 0
    padded = data + (b"\0" if len(data) & 1 else b"")
    for i in range(0, len(padded), 2):
        if i == offset or i == offset + 2:
            continue
        total += padded[i] | (padded[i + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(data)) & 0xFFFFFFFF


def load_exports(path):
    names = set()
    for line in Path(path).read_text(encoding="ascii").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.add(line)
    return names


def undecorate(name):
    m = re.fullmatch(r"_?([A-Za-z_][A-Za-z0-9_]*)@\d+", name)
    return m.group(1) if m else name


def audit(pe, exports):
    errors = []
    if pe.machine != 0x14C:
        errors.append("machine %#x is not i386" % pe.machine)
    if pe.subsystem != IMAGE_SUBSYSTEM_NATIVE:
        errors.append("subsystem %d is not native (1)" % pe.subsystem)
    if pe.characteristics & IMAGE_FILE_RELOCS_STRIPPED:
        errors.append("the relocations-stripped flag is set")
    if not pe.characteristics & IMAGE_FILE_EXECUTABLE_IMAGE:
        errors.append("not marked executable")
    if pe.characteristics & IMAGE_FILE_DLL:
        errors.append("marked as a DLL")
    if pe.dirs[DIR_TLS][0]:
        errors.append("has a TLS directory")
    if pe.dirs[DIR_DELAY_IMPORT][0]:
        errors.append("has delay-load imports")
    reloc_rva, reloc_size = pe.dirs[DIR_BASERELOC]
    if not reloc_rva or reloc_size <= 8:
        errors.append("no base relocations")
    for name, _va, _vsize, _rptr, _rsize, flags in pe.sections:
        if name not in ALLOWED_SECTIONS:
            errors.append("section %s is not one of %s" % (name, " ".join(ALLOWED_SECTIONS)))
        if flags & SCN_EXECUTE and flags & SCN_WRITE:
            errors.append("section %s is writable and executable" % name)
    s = pe.section_of(pe.entry)
    if not pe.entry or s is None or s[0] != ".text":
        errors.append("entry point %#x is not in .text" % pe.entry)
    want = pe_checksum(pe.data, pe.checksum_offset)
    if pe.checksum != want:
        errors.append("checksum %#x, should be %#x" % (pe.checksum, want))

    imports = pe.imports()
    for dll, name, ordinal in imports:
        if dll.lower() not in ALLOWED_DLLS:
            errors.append("import from %s: %s" % (dll, name or "#%d" % ordinal))
        elif name is None:
            errors.append("import by ordinal: %s #%d" % (dll, ordinal))
        elif undecorate(name) not in exports:
            errors.append("%s!%s is not exported by Windows 98 SE" % (dll, name))
    return errors, imports


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("--exports", help="the export list to audit against")
    ap.add_argument("--list", action="store_true", help="print the imports only")
    ap.add_argument("image")
    args = ap.parse_args(argv[1:])
    tag = "check_imports: %s" % Path(args.image).name
    try:
        pe = PE(Path(args.image).read_bytes())
        if args.list:
            for dll, name, ordinal in pe.imports():
                print(dll, name if name is not None else "#%d" % ordinal)
            return 0
        if not args.exports:
            ap.error("--exports or --list is required")
        errors, imports = audit(pe, load_exports(args.exports))
    except (PEError, OSError, struct.error, ValueError) as e:
        print("%s: FAIL: %s" % (tag, e), file=sys.stderr)
        return 1
    if errors:
        for e in errors:
            print("%s: FAIL: %s" % (tag, e), file=sys.stderr)
        return 1
    print("%s: OK: %d imports, all from NDIS.SYS and exported by Windows 98 SE; "
          "sections %s; %d bytes of relocations; native, no TLS, checksum %08x"
          % (tag, len(imports), " ".join(s[0] for s in pe.sections),
             pe.dirs[DIR_BASERELOC][1], pe.checksum))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
