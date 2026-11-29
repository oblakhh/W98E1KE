#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""xcheck.py --cc CC --out DIR - check ndis/ndis5.h against MinGW's ddk/ndis.h.

ndis5.h copies its layouts and constants from MinGW-w64's ddk/ndis.h (the
Windows 2000 DDK's NDIS 5.0 interface), which does not compile as it ships
(docs/toolchain.md). This script makes a repaired copy in DIR, compiles one
probe against each header with the cross compiler, and compares:
every NDIS_STATUS_*, NDIS_ERROR_CODE_*, OID_*, NDIS_PACKET_TYPE_*,
NDIS_MAC_OPTION_*, NDIS_ATTRIBUTE_*, CmResourceType* macro and every Ndis*
enumerator ndis5.h defines; the size and field offsets of the structures it
declares; the NDIS_MINIPORT_BLOCK offsets E1K_MB_*; and that the opaque
interrupt and timer storage is at least NT's size. Values are read back
from the assembler output (no program runs). Standard library only.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NDIS5 = HERE.parent / "ndis5.h"

# (our expression, MinGW's expression, relation)
LAYOUT = [
    ("sizeof(NDIS_PHYSICAL_ADDRESS)", None, "=="),
    ("sizeof(NDIS_STRING)", None, "=="),
    ("offsetof(NDIS_STRING, Buffer)", None, "=="),
    ("sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, Flags)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Memory.Start)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Memory.Length)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Port.Length)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Interrupt.Level)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Interrupt.Vector)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Interrupt.Affinity)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.Dma.Channel)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_LIST, Count)", None, "=="),
    ("offsetof(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors)", None, "=="),
    ("sizeof(NDIS_CONFIGURATION_PARAMETER)", None, "=="),
    ("offsetof(NDIS_CONFIGURATION_PARAMETER, ParameterData)", None, "=="),
    ("offsetof(NDIS_CONFIGURATION_PARAMETER, ParameterData.StringData.Buffer)", None, "=="),
    ("offsetof(NDIS_CONFIGURATION_PARAMETER, ParameterData.BinaryData.Buffer)", None, "=="),
    ("sizeof(NDIS_MINIPORT_CHARACTERISTICS)", None, "=="),
    ("offsetof(NDIS_BUFFER, Next)", "offsetof(MDL, Next)", "=="),
    ("E1K_MB_ETH_DB", "offsetof(NDIS_MINIPORT_BLOCK, EthDB)", "=="),
    ("E1K_MB_ETH_RX_INDICATE", "offsetof(NDIS_MINIPORT_BLOCK, EthRxIndicateHandler)", "=="),
    ("E1K_MB_ETH_RX_COMPLETE", "offsetof(NDIS_MINIPORT_BLOCK, EthRxCompleteHandler)", "=="),
    ("NDIS_DMA_32BITS", None, "=="),
    ("sizeof(ANSI_STRING)", None, "=="),
    ("offsetof(ANSI_STRING, Buffer)", None, "=="),
    ("sizeof(NDIS_MINIPORT_INTERRUPT)", None, ">="),
    ("sizeof(NDIS_MINIPORT_TIMER)", None, ">="),
]

CHAR_FIELDS = [
    "MajorNdisVersion", "MinorNdisVersion", "Reserved", "CheckForHangHandler",
    "DisableInterruptHandler", "EnableInterruptHandler", "HaltHandler",
    "HandleInterruptHandler", "InitializeHandler", "ISRHandler",
    "QueryInformationHandler", "ReconfigureHandler", "ResetHandler", "SendHandler",
    "SetInformationHandler", "TransferDataHandler", "ReturnPacketHandler",
    "SendPacketsHandler", "AllocateCompleteHandler", "CoCreateVcHandler",
    "CoDeleteVcHandler", "CoActivateVcHandler", "CoDeactivateVcHandler",
    "CoSendPacketsHandler", "CoRequestHandler",
]
LAYOUT += [("offsetof(NDIS_MINIPORT_CHARACTERISTICS, %s)" % f, None, "==")
           for f in CHAR_FIELDS]

CONST_RE = re.compile(r"^#define\s+((?:NDIS_STATUS_|NDIS_ERROR_CODE_|OID_|NDIS_PACKET_TYPE_|"
                      r"NDIS_MAC_OPTION_|NDIS_ATTRIBUTE_|CmResourceType)\w+)\s", re.M)
ENUM_RE = re.compile(r"^\s+(Ndis\w+)\s*=", re.M)


def find_mingw_ndis_h(cc):
    """the ddk/ndis.h the cross compiler would include"""
    out = subprocess.run([cc, "-xc", "-E", "-v", "-"], input="", capture_output=True,
                         text=True, check=True).stderr
    dirs, inside = [], False
    for line in out.splitlines():
        if line.startswith("#include <...> search starts here"):
            inside = True
        elif line.startswith("End of search list"):
            inside = False
        elif inside:
            dirs.append(line.strip())
    for d in dirs:
        p = Path(d) / "ddk" / "ndis.h"
        if p.is_file():
            return p
    raise SystemExit("xcheck: FAIL: no ddk/ndis.h in %s's include path" % cc)


def repaired_copy(src, dst):
    """MinGW's ndis.h with its two defects repaired (docs/toolchain.md)"""
    text = src.read_text(encoding="latin-1")
    # a missing comma between two parameters of NdisMWanIndicateReceiveComplete
    text, n1 = re.subn(r"(IN NDIS_HANDLE\s+MiniportAdapterHandle)(\s+IN NDIS_HANDLE\s+NdisLinkContext\))",
                       r"\1,\2", text)
    # NDIS_REQUEST_TYPE, defined again by ntddndis.h
    text, n2 = re.subn(r"typedef enum _NDIS_REQUEST_TYPE \{.*?\} NDIS_REQUEST_TYPE, \*PNDIS_REQUEST_TYPE;",
                       "", text, count=1, flags=re.S)
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(text, encoding="latin-1")
    return n1, n2


def probe(cc, out_dir, name, prologue, exprs, incs):
    lines = [prologue, "#include <stddef.h>", "void xcheck_probe(void);",
             "void xcheck_probe(void)", "{"]
    for i, e in enumerate(exprs):
        lines.append('    __asm__ __volatile__("#XCHECK %d %%c0" :: "i"((long)(%s)));' % (i, e))
    lines.append("}")
    c = out_dir / (name + ".c")
    c.write_text("\n".join(lines) + "\n")
    r = subprocess.run([cc, "-std=gnu11", "-w", "-S", "-o", "-"] + incs + [str(c)],
                       capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stderr)
        raise SystemExit("xcheck: FAIL: the %s probe does not compile" % name)
    vals = {}
    for m in re.finditer(r"#XCHECK (\d+) (-?\d+)", r.stdout):
        vals[int(m.group(1))] = int(m.group(2)) & 0xFFFFFFFF
    return vals


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.strip().splitlines()[0])
    ap.add_argument("--cc", default="i686-w64-mingw32-gcc")
    ap.add_argument("--out", default="build/xcheck")
    args = ap.parse_args(argv[1:])
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    hdr = NDIS5.read_text()
    pairs = [(n, n, "==") for n in CONST_RE.findall(hdr)]
    pairs += [(n, n, "==") for n in ENUM_RE.findall(hdr)]
    pairs += [(o, m or o, rel) for o, m, rel in LAYOUT]

    mingw = find_mingw_ndis_h(args.cc)
    n1, n2 = repaired_copy(mingw, out / "inc" / "ddk" / "ndis.h")
    ours = probe(args.cc, out, "ours", '#include "ndis5.h"', [p[0] for p in pairs],
                 ["-I" + str(NDIS5.parent)])
    theirs = probe(args.cc, out, "mingw",
                   "#define NDIS_MINIPORT_DRIVER 1\n#define NDIS50_MINIPORT 1\n"
                   "#include <ddk/ndis.h>",
                   [p[1] for p in pairs], ["-I" + str(out / "inc"), "-I" + str(mingw.parent)])

    bad = 0
    for i, (o, m, rel) in enumerate(pairs):
        a, b = ours.get(i), theirs.get(i)
        ok = a is not None and b is not None and (a == b if rel == "==" else a >= b)
        if not ok:
            bad += 1
            print("xcheck: FAIL: %s = %s, MinGW %s = %s (want %s)"
                  % (o, a if a is None else "%#x" % a, m, b if b is None else "%#x" % b, rel),
                  file=sys.stderr)
    if bad:
        return 1
    print("xcheck: OK: %d constants and layouts of ndis/ndis5.h agree with %s "
          "(repairs applied: %d comma, %d enum)" % (len(pairs), mingw, n1, n2))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
