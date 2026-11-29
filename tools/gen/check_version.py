#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
"""check_version.py - the release version agrees with itself (`make test`).

include/version.h is the one place the version is kept; the driver takes it
from there at build time, install/kit.sh and the release workflow read it.
The places that cannot include a header keep a copy, checked here
(docs/build.md "The version"):

- version.h itself: E1K_VERSION_STR spells E1K_VERSION_MAJOR, _MINOR and
  _PATCH, and E1K_NAME_STR is set;
- install/W98E1KE.INF names the name and the version in its first 5 lines;
- the user documents name both in their first 12 lines: README.md,
  RELEASE-NOTES.md (the kit's RELNOTES.TXT) and install/README.md (the kit's
  README.TXT);
- RELEASE-NOTES.md has a "## <name> <version>" heading (the release
  workflow takes the release's text from that section).

Usage: python3 -I tools/gen/check_version.py [repository root]
Prints the version; exits non-zero on a mismatch.
"""
import re
import sys
from pathlib import Path

HEADER = "include/version.h"
INF = ("install/W98E1KE.INF", 5)
DOCS = (("README.md", 12), ("RELEASE-NOTES.md", 12), ("install/README.md", 12))


def head(path, n):
    return path.read_text(errors="replace").splitlines()[:n]


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
    try:
        hdr = (root / HEADER).read_text()
    except OSError as e:
        print(f"check_version: {HEADER}: {e.strerror}")
        return 1
    defs = dict(re.findall(r"^#define[ \t]+(E1K_(?:VERSION|NAME)_\w+)[ \t]+(.+?)[ \t]*(?:/\*.*)?$", hdr, re.M))
    errors = []
    try:
        nums = [int(defs["E1K_VERSION_" + k]) for k in ("MAJOR", "MINOR", "PATCH")]
    except (KeyError, ValueError) as e:
        print(f"check_version: {HEADER}: a number is missing or not decimal ({e})")
        return 1
    ver = "%d.%d.%d" % tuple(nums)
    if defs.get("E1K_VERSION_STR") != f'"{ver}"':
        errors.append(f"{HEADER}: E1K_VERSION_STR is {defs.get('E1K_VERSION_STR')}, the numbers say \"{ver}\"")
    name = defs.get("E1K_NAME_STR", "").strip('"')
    if not name:
        errors.append(f"{HEADER}: no E1K_NAME_STR")
    # the version as a word: not part of 10.0.1 or 0.0.12 or 0.0.1.5
    word = re.compile(r"(?<![\d.])" + re.escape(ver) + r"(?!\d|\.\d)")

    for doc, n in (INF,) + DOCS:
        try:
            lines = head(root / doc, n)
        except OSError as e:
            errors.append(f"{doc}: {e.strerror}")
            continue
        if not any(word.search(line) for line in lines):
            errors.append(f"{doc}: the version {ver} is not in its first {n} lines")
        if name and not any(name in line for line in lines):
            errors.append(f"{doc}: the name {name} is not in its first {n} lines")

    try:
        notes = (root / "RELEASE-NOTES.md").read_text(errors="replace")
    except OSError:
        notes = ""
    if not re.search(r"^## " + re.escape(name) + " " + re.escape(ver) + r"(?![\d.])", notes, re.M):
        errors.append(f"RELEASE-NOTES.md: no '## {name} {ver}' heading")

    for e in errors:
        print("check_version: " + e)
    if errors:
        return 1
    print(f"== {name} {ver}: version.h, the INF and the user documents agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
