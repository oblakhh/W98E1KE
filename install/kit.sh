#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# kit.sh - the W98E1KE kit for end users, from what `make` built: `make kit`
# (docs/build.md "`make kit`").
#
#   build/kit/W98E1KE/           the folder to copy to a Windows 98 PC (8.3
#                                names; a name no INF installs into)
#   build/w98e1ke-<label>.zip    the same folder as one file
#
# The kit: W98E1KE.SYS (build/win98/), E1KLOG.EXE (build/tools/, the log
# dump tool), W98E1KE.INF, RESERVE.REG and RESFREE.REG (install/; the
# memory reservation of docs/windows98-ndis.md "Resources"), TCPWIN.REG and
# TCPDEF.REG (install/; the TCP receive window, README.TXT "Faster TCP"), README.TXT
# (install/README.md down to its kit-end marker), RELNOTES.TXT
# (RELEASE-NOTES.md), LICENSE.TXT
# (LICENSE), NOTICE.TXT (NOTICE: Intel's BSD notice for the ported code). Text files get CR LF line ends (Notepad, the DOS prompt, the
# INF parser).
#
# <label> is the version of include/version.h, followed by $E1K_BUILD when
# that is set (a development build: "-dev.<UTC time>.g<commit>", set by the
# release workflow). The label shows in README.TXT's version line.
#
# The zip is reproducible: sorted names, every time set to the commit's
# (UTC), fixed modes, no extra attributes (zip -X).
set -eu
cd "$(dirname "$0")/.."
VER=$(sed -n 's/^#define E1K_VERSION_STR *"\([^"]*\)".*/\1/p' include/version.h)
[ -n "$VER" ] || { echo "kit.sh: no E1K_VERSION_STR in include/version.h" >&2; exit 1; }
LABEL=$VER${E1K_BUILD:-}
SYS=build/win98/W98E1KE.SYS
LOGEXE=build/tools/E1KLOG.EXE
OUT=build/kit
K=$OUT/W98E1KE
ZIP=build/w98e1ke-$LABEL.zip

for f in "$SYS" "$LOGEXE" install/W98E1KE.INF install/RESERVE.REG install/RESFREE.REG install/TCPWIN.REG install/TCPDEF.REG install/README.md RELEASE-NOTES.md LICENSE NOTICE; do
  [ -f "$f" ] || { echo "kit.sh: missing $f (run make; the INF and documents are in the repository)" >&2; exit 1; }
done

rm -rf "$OUT" build/w98e1ke-*.zip
mkdir -p "$K"

txt() {     # source (- for stdin), name in the kit: CR LF line ends
  if [ "$1" = - ]; then sed 's/\r*$/\r/' > "$K/$2"; else sed 's/\r*$/\r/' "$1" > "$K/$2"; fi
}

cp "$SYS"                    "$K/W98E1KE.SYS"
cp "$LOGEXE"                 "$K/E1KLOG.EXE"
txt install/W98E1KE.INF      W98E1KE.INF
txt install/RESERVE.REG      RESERVE.REG
txt install/RESFREE.REG      RESFREE.REG
txt install/TCPWIN.REG       TCPWIN.REG
txt install/TCPDEF.REG       TCPDEF.REG
# README.TXT: install/README.md down to its kit-end marker (the rest is for
# developers), the development label in its version line
sed '/^<!-- kit-end/,$d' install/README.md \
  | sed -e "1,12s/Version $VER\([^0-9]\)/Version $LABEL\1/" -e "1,12s/Version $VER\$/Version $LABEL/" \
  | txt - README.TXT
txt RELEASE-NOTES.md         RELNOTES.TXT
txt LICENSE                  LICENSE.TXT
txt NOTICE                   NOTICE.TXT

export TZ=UTC
T=$(git -c safe.directory='*' log -1 --format=%cd --date=format-local:%Y%m%d%H%M.%S 2>/dev/null || true)
[ -n "$T" ] || T=202601010000.00
find "$K" -type d -exec chmod 755 {} +
find "$K" -type f -exec chmod 644 {} +
find "$K" -exec touch -t "$T" {} +
command -v zip >/dev/null 2>&1 || { echo "kit.sh: zip not found" >&2; exit 1; }
(cd "$OUT" && find W98E1KE | LC_ALL=C sort | zip -q -X -D "../$(basename "$ZIP")" -@)
echo "kit: $K"
(cd "$K" && find . -type f | LC_ALL=C sort | sed 's|^\./|  |')
echo "kit: $ZIP"
