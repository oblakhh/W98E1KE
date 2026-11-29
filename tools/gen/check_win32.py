#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""check_win32.py - audit a Win32 test program against Windows 98 SE's DLLs.

  check_win32.py check EXE --exports DIR [--dlls kernel32,wsock32]
  check_win32.py exports DLL        print a DLL's exported names, one per line

The guest test programs (tools/win98/) are ordinary Win32 executables, not
drivers, so check_imports.py's driver audit (NDIS.SYS only, native
subsystem) does not fit them; this wrapper reuses its PE reader and checks
  - every import is by name, from a DLL in --dlls (default: every DLL that
    has a list in DIR), and in DIR/<dll>.txt (Windows 98 SE's exports;
    `exports` makes such a list from the DLL itself);
  - a 32-bit i386 image, console or GUI subsystem, subsystem version at
    most 4.0 (what Windows 98 loads), no TLS directory, no delay-load
    imports.
Names are compared case-sensitively, DLL names case-insensitively.
Standard library only; run with python3 -I.
"""
import argparse
import importlib.util
import struct
import sys
from pathlib import Path

# no __pycache__ in the checkout (in the build container it would be root's)
sys.dont_write_bytecode = True
_spec = importlib.util.spec_from_file_location(
    "check_imports", Path(__file__).resolve().parent / "check_imports.py")
ci = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ci)

DIR_EXPORT = 0


def exports(pe):
    rva, _size = pe.dirs[DIR_EXPORT]
    if not rva:
        return []
    o = pe.off(rva)
    (_flags, _ts, _maj, _min, _name, _base, _nfunc, nnames,
     _funcs, names, _ords) = struct.unpack_from("<IIHHIIIIIII", pe.data, o)
    out = []
    for i in range(nnames):
        nrva = struct.unpack_from("<I", pe.data, pe.off(names) + 4 * i)[0]
        out.append(pe.cstr(nrva))
    return out


def check(pe, expdir, dlls):
    errors = []
    lists = {}
    for f in Path(expdir).glob("*.txt"):
        lists[f.stem.lower()] = ci.load_exports(f)
    allowed = {d.lower() for d in dlls} if dlls else set(lists)
    if pe.machine != 0x14C:
        errors.append("machine %#x is not i386" % pe.machine)
    if pe.subsystem not in (2, 3):
        errors.append("subsystem %d is neither GUI (2) nor console (3)" % pe.subsystem)
    opt = struct.unpack_from("<I", pe.data, 0x3C)[0] + 24
    major, minor = struct.unpack_from("<HH", pe.data, opt + 48)
    if (major, minor) > (4, 0):
        errors.append("subsystem version %d.%d is above 4.0" % (major, minor))
    if pe.dirs[ci.DIR_TLS][0]:
        errors.append("has a TLS directory")
    if pe.dirs[ci.DIR_DELAY_IMPORT][0]:
        errors.append("has delay-load imports")
    imports = pe.imports()
    for dll, name, ordinal in imports:
        base = dll.lower().rsplit(".", 1)[0]
        if base not in allowed:
            errors.append("import from %s: %s" % (dll, name or "#%d" % ordinal))
        elif base not in lists:
            errors.append("no export list %s/%s.txt" % (expdir, base))
        elif name is None:
            errors.append("import by ordinal: %s #%d" % (dll, ordinal))
        elif name not in lists[base]:
            errors.append("%s!%s is not exported by Windows 98 SE" % (dll, name))
    return errors, imports


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("cmd", choices=["check", "exports"])
    ap.add_argument("image")
    ap.add_argument("--exports", help="check: the directory of export lists")
    ap.add_argument("--dlls", help="check: the DLLs allowed, comma-separated (no .dll)")
    args = ap.parse_args(argv[1:])
    tag = "check_win32: %s" % Path(args.image).name
    try:
        pe = ci.PE(Path(args.image).read_bytes())
        if args.cmd == "exports":
            for n in sorted(exports(pe)):
                print(n)
            return 0
        if not args.exports:
            ap.error("check needs --exports DIR")
        errors, imports = check(pe, args.exports,
                                args.dlls.split(",") if args.dlls else None)
    except (ci.PEError, OSError, struct.error, ValueError) as e:
        print("%s: FAIL: %s" % (tag, e), file=sys.stderr)
        return 1
    if errors:
        for e in errors:
            print("%s: FAIL: %s" % (tag, e), file=sys.stderr)
        return 1
    dlls = sorted({d.upper() for d, _n, _o in imports})
    print("check_win32: %s: OK: %d imports from %s, all exported by Windows 98 SE"
          % (Path(args.image).name, len(imports), " ".join(dlls)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
