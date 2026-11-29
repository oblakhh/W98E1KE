#!/bin/sh
# SPDX-License-Identifier: MIT
# make-vm.sh - create the VM's disks from the base image, once
# (docs/development.md "The disks").
#
# The base image ($BASE, VM_BASE) is a Windows 98 SE installation of your
# own: install Windows 98 SE from your own media (the original CD, or e.g.
# Windows 9x QuickInstall) into a qcow2 image with one FAT32 partition at
# 1 MiB.
#
#   tools/vm/make-vm.sh
#
# C: ($DISK) is a standalone qcow2 copy of $BASE, not an overlay: the base
# file is only read (qemu-img convert -U), and the working disk keeps its own
# offline snapshots. On the way, while the copy is a raw image, mtools sets
# MSDOS.SYS [Options] (boot menu with "Logged (\BOOTLOG.TXT)" as the default
# after 2 s, no logo, ScanDisk without questions after an unclean shutdown)
# and writes C:\RCAGENT.KEY (RCAGENT's token) from $RCAGENT_KEY_FILE when
# that exists. The result is snapshot "base".
#
# D: ($TRANSFER) is 2 GiB raw with an MBR and one FAT32 LBA partition at
# 1 MiB (Windows 98 does not use an unpartitioned fixed disk). mtools reach it
# as $TRANSFER_MT. RCAGENT's build ($RCAGENT_DIR/build) goes to D:\RCAGENT.
#
# Existing disks are left alone. Delete one to make it again.
set -e
. "$(dirname "$0")/vm.conf"
export MTOOLS_SKIP_CHECK=1
if pgrep -f "qemu-system.*file=$DISK" > /dev/null; then
  echo "make-vm.sh: the VM is running; shut it down first" >&2; exit 1
fi
mkdir -p "$VM_DIR"

if [ ! -f "$DISK" ]; then
  [ -f "$BASE" ] || { echo "make-vm.sh: no base image $BASE: install Windows 98 SE from your own media into it (docs/development.md, The disks)" >&2; exit 1; }
  RAW=$VM_DIR/.c-new.raw
  trap 'rm -f "$RAW" "$RAW.msdos"' EXIT
  qemu-img convert -U -O raw "$BASE" "$RAW"
  mtype -i "$RAW@@1M" ::/MSDOS.SYS > "$RAW.msdos"
  # [Options]: set each key (replace or add right after the section header).
  # CR LF kept, the padding comment lines (MSDOS.SYS must stay > 1024 bytes) too
  python3 -I - "$RAW.msdos" <<'PY'
import sys
want = {"BootMenu": "1", "BootMenuDefault": "2", "BootMenuDelay": "2",
        "Logo": "0", "AutoScan": "2"}
p = sys.argv[1]
lines = open(p, "rb").read().decode("latin-1").replace("\r\n", "\n").split("\n")
out, insec = [], False
for l in lines:
    s = l.strip()
    if s.startswith("["):
        insec = s.lower() == "[options]"
        out.append(l)
        if insec:
            out += [f"{k}={v}" for k, v in want.items()]
        continue
    if insec and "=" in s and s.split("=")[0].strip().lower() in {k.lower() for k in want}:
        continue
    out.append(l)
open(p, "wb").write("\r\n".join(out).encode("latin-1"))
PY
  mattrib -i "$RAW@@1M" -r -s -h ::/MSDOS.SYS
  mcopy -o -i "$RAW@@1M" "$RAW.msdos" ::/MSDOS.SYS
  mattrib -i "$RAW@@1M" +r +s +h ::/MSDOS.SYS
  if [ -f "$RCAGENT_KEY_FILE" ]; then
    mcopy -o -i "$RAW@@1M" "$RCAGENT_KEY_FILE" ::/RCAGENT.KEY
  else
    echo "make-vm.sh: no $RCAGENT_KEY_FILE: C:\\RCAGENT.KEY not written (docs/development.md, Remote control: RCAGENT)" >&2
  fi
  qemu-img convert -O qcow2 "$RAW" "$DISK.new"
  qemu-img check -q "$DISK.new"
  qemu-img snapshot -c base "$DISK.new"
  mv "$DISK.new" "$DISK"
  echo "make-vm.sh: $DISK made from $BASE (snapshot base)"
fi

if [ ! -f "$TRANSFER" ]; then
  qemu-img create -q -f raw "$TRANSFER" 2G
  echo 'start=2048, type=c' | sfdisk -q "$TRANSFER"
  # partition from sector 2048 to the end: 2047 MiB in 1 KiB blocks
  mkfs.fat -F 32 -n TRANSFER --offset 2048 -h 2048 "$TRANSFER" $((2047 * 1024)) > /dev/null
  echo "make-vm.sh: $TRANSFER made"
fi
mdir -i "$TRANSFER_MT" ::/ > /dev/null

A=$RCAGENT_DIR/build
if [ -f "$A/rcagent/rcagent.exe" ]; then
  mmd -i "$TRANSFER_MT" ::/RCAGENT 2> /dev/null || true
  mcopy -o -i "$TRANSFER_MT" "$A/rcagent/rcagent.exe" ::/RCAGENT/RCAGENT.EXE
  [ -f "$A/rcinput/rcinput.vxd" ] && mcopy -o -i "$TRANSFER_MT" "$A/rcinput/rcinput.vxd" ::/RCAGENT/RCINPUT.VXD
  echo "make-vm.sh: RCAGENT from $A on D:\\RCAGENT"
else
  echo "make-vm.sh: no $A/rcagent/rcagent.exe (build RCAGENT there first)" >&2
fi
