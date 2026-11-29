#!/bin/sh
# SPDX-License-Identifier: MIT
# vmget.sh FILE... - copy files off C: into $OUT (docs/development.md "Logs and looking inside the guest").
#
#   tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT
#
# Reads a raw copy of $DISK's current state (qemu-img convert -U, mtools at
# 1 MiB). Meant for a VM that is off: while Windows runs, what it wrote in
# this boot may still be in its cache. With the VM running, the agent is
# the way (remote.sh get).
set -e
. "$(dirname "$0")/vm.conf"
[ $# -gt 0 ] || { echo "usage: vmget.sh FILE..." >&2; exit 2; }
pgrep -f "qemu-system.*file=$DISK" > /dev/null && echo "vmget.sh: the VM is running: files written in this boot may be stale" >&2
mkdir -p "$OUT"
RAW=$VM_DIR/.c-get.raw
trap 'rm -f "$RAW"' EXIT
qemu-img convert -U -O raw "$DISK" "$RAW"
for f in "$@"; do
  MTOOLS_SKIP_CHECK=1 mcopy -o -n -i "$RAW@@1M" "::/$f" "$OUT/$(basename "$f")" && echo "$OUT/$(basename "$f")"
done
