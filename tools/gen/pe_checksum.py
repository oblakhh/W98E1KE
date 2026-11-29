#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""pe_checksum.py IMAGE... - write the PE optional header's CheckSum.

GNU ld leaves the field 0. NT checks it for boot drivers only and Windows 98
is not known to check it at all; the driver carries a correct one anyway,
as images from Microsoft's linker do (docs/toolchain.md). The algorithm is
imagehlp's CheckSumMappedFile: the 16-bit one's-complement-style sum of the
file with the field itself taken as 0, plus the file length.
Standard library only; run with python3 -I.
"""
import struct
import sys


def checksum_offset(data):
    if data[:2] != b"MZ":
        raise ValueError("not an MZ image")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("no PE signature")
    return pe + 24 + 64  # optional header + CheckSum's offset (PE32 and PE32+)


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


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip().splitlines()[0], file=sys.stderr)
        return 2
    for path in argv[1:]:
        with open(path, "rb") as f:
            data = bytearray(f.read())
        off = checksum_offset(data)
        struct.pack_into("<I", data, off, pe_checksum(bytes(data), off))
        with open(path, "wb") as f:
            f.write(data)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
