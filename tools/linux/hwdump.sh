#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# hwdump.sh - the reference dump of an 82579 under Linux (docs/testing.md
# "The reference dump", tools/README.md). Run as root on a Linux live system on the PC
# with the 82579; writes one directory and a .tar.gz of it.
#
#   sudo sh hwdump.sh [--dev 0000:00:19.0] [--iface IF] [--out DIR] [--no-load] [--dry-run]
#
#   --dev BDF   the 82579's PCI function (default 0000:00:19.0)
#   --iface IF  its network interface (default: the one sysfs names for --dev)
#   --out DIR   where the dump goes (default ./hwdump-<host>-<date>)
#   --no-load   do not load e1000e nor bring the interface up: dump the state
#               as found
#   --dry-run   print what would run, run nothing
#
# Best booted with the kernel parameters `modprobe.blacklist=e1000e
# iomem=relaxed`: the script then dumps the controller as the BIOS left it
# (what Windows 98's driver finds) before e1000e loads, loads e1000e, brings
# the interface up, waits for the link and dumps Linux's state. Without
# iomem=relaxed the direct register dump with e1000e loaded is refused by the
# kernel (e1000e holds BAR0 exclusively); everything else still runs.
#
# The script itself never writes to the hardware: lspci, dmidecode, ethtool's
# read commands, and hwdump.py's read-only mappings. Linux's
# e1000e drives the chip when it is loaded (modprobe, link up); --no-load leaves even that
# out. Every step's output goes to a file with the command at its top; a step
# that fails is recorded and the script goes on.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
PY="python3 -I $HERE/hwdump.py"
DEV=0000:00:19.0
IFACE=
OUT=
LOAD=1
DRY=0
while [ $# -gt 0 ]; do
  case $1 in
    --dev) DEV=$2; shift ;;
    --iface) IFACE=$2; shift ;;
    --out) OUT=$2; shift ;;
    --no-load) LOAD=0 ;;
    --dry-run) DRY=1 ;;
    *) sed -n '5,21p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
  esac
  shift
done
case $DEV in *:*:*) ;; *) DEV=0000:$DEV ;; esac
SHORT=${DEV#0000:}
[ -n "$OUT" ] || OUT=./hwdump-$(hostname -s 2>/dev/null || echo pc)-$(date +%Y%m%d-%H%M%S)
P=/sys/bus/pci/devices/$DEV

say() { echo "hwdump: $*"; }

# cap FILE CMD...: run CMD (through sh -c), its output and exit code into $OUT/FILE
cap() {
  f=$1; shift
  if [ $DRY = 1 ]; then echo "  $f: $*"; return 0; fi
  { echo "# $*"; sh -c "$*" 2>&1; echo "# exit $?"; } >> "$OUT/$f"
}
# raw FILE CMD...: the command's standard output alone into $OUT/FILE (binary dumps)
raw() {
  f=$1; shift
  if [ $DRY = 1 ]; then echo "  $f: $*"; return 0; fi
  sh -c "$*" > "$OUT/$f" 2>> "$OUT/errors.txt" || echo "# $* failed" >> "$OUT/errors.txt"
}

find_iface() {
  [ -n "$IFACE" ] && return 0
  for n in "$P"/net/*; do [ -e "$n" ] && IFACE=$(basename "$n") && return 0; done
  return 1
}
bound() { [ -e "$P/driver" ]; }

if [ $DRY = 0 ]; then
  [ "$(id -u)" = 0 ] || say "not root: dmidecode, /dev/mem, the BARs, ACPI tables and parts of lspci will fail (recorded)"
  mkdir -p "$OUT" || exit 1
  say "writing $OUT"
else
  say "dry run: the files and the commands"
fi
[ -e "$P" ] || say "no PCI function $DEV: its parts are recorded as failed"

# 1. the system
cap system.txt "date -u; uname -a; cat /proc/cmdline; cat /etc/os-release; id"
cap system.txt "cat /sys/kernel/security/lockdown"
cap dmi.txt "dmidecode -s system-manufacturer; dmidecode -s system-product-name; dmidecode -s baseboard-product-name; dmidecode -s baseboard-version; dmidecode -s bios-vendor; dmidecode -s bios-version; dmidecode -s bios-release-date; dmidecode -s processor-version"
cap dmi.txt "dmidecode"

# 2. PCI: the tree, every device, the 82579 in full, the LPC bridge (PIRQ routing)
cap pci.txt "lspci -tvnn"
cap pci.txt "lspci -nnvvv"
cap pci-dev.txt "lspci -nnvvv -s $SHORT"
cap pci-dev.txt "lspci -xxxx -s $SHORT"
cap pci-dev.txt "for f in vendor device subsystem_vendor subsystem_device revision class irq power_state enable resource; do echo \"\$f: \$(cat $P/\$f)\"; done; ls -l $P/driver"
cap pci-xxx.txt "lspci -xxx"
cap pci-lpc.txt "lspci -nnvvv -xxx -s 00:1f.0"

# 3. interrupts and resources
cap interrupts.txt "cat /proc/interrupts"
cap interrupts.txt "cat /proc/iomem; cat /proc/ioports"

# 4. the BIOS's PCI IRQ routing ($PIR), the PCH's PIRQ registers, ACPI _PRT
cap irq-routing.txt "$PY pir --slot 0x$(echo "$SHORT" | cut -d: -f2 | cut -d. -f1)"
cap irq-routing.txt "$PY lpc"
cap irq-routing.txt "$PY acpi"
if [ $DRY = 0 ]; then
  mkdir -p "$OUT/acpi" && cp -r /sys/firmware/acpi/tables/. "$OUT/acpi/" 2>> "$OUT/errors.txt"
else
  echo "  acpi/: cp -r /sys/firmware/acpi/tables/."
fi

# 5. the registers before e1000e (as the BIOS left them), when it is not bound
if [ $DRY = 1 ] || ! bound; then
  cap mmio-bios.txt "$PY mmio --dev $DEV"
else
  cap mmio-bios.txt "echo 'not dumped: $(basename "$(readlink -f "$P/driver")") was already bound to $DEV (boot with modprobe.blacklist=e1000e for this part)'"
fi

# 6. Linux e1000e: load it, link up, wait for the link
if [ $LOAD = 1 ] && { [ $DRY = 1 ] || [ -e "$P" ]; }; then
  if [ $DRY = 1 ]; then
    echo "  (load): modprobe e1000e if not loaded; ip link set IF up; wait up to 20 s for the carrier"
  else
    [ -d /sys/module/e1000e ] || { say "loading e1000e"; cap linux.txt "modprobe e1000e"; }
    i=0; while ! find_iface && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
    if find_iface; then
      cap linux.txt "ip link set dev $IFACE up"
      i=0
      while [ "$(cat /sys/class/net/$IFACE/carrier 2>/dev/null)" != 1 ] && [ $i -lt 20 ]; do sleep 1; i=$((i + 1)); done
      cap linux.txt "echo carrier \$(cat /sys/class/net/$IFACE/carrier) after $i s"
      sleep 2
    fi
  fi
fi
find_iface || { [ $DRY = 1 ] && IFACE=IF; } || say "no network interface for $DEV"

# 7. what e1000e reports
cap linux.txt "dmesg | grep -i -E 'e1000e|$SHORT'"
cap dmesg.txt "dmesg"
cap linux.txt "modinfo e1000e"
cap linux.txt "for f in /sys/module/e1000e/parameters/*; do echo \"\$f: \$(cat \$f)\"; done"
if [ -n "$IFACE" ]; then
  cap linux.txt "ip -d link show dev $IFACE; ip addr show dev $IFACE"
  for o in "" -i -a -k -c -g -S --show-eee -d -e; do
    cap ethtool.txt "ethtool $o $IFACE"
  done
  raw ethtool-d.bin "ethtool -d $IFACE raw on"
  raw ethtool-e.bin "ethtool -e $IFACE raw on"
  cap mii.txt "$PY mii --iface $IFACE"
fi

# 8. the registers with e1000e running (needs iomem=relaxed while it is bound)
cap mmio-linux.txt "$PY mmio --dev $DEV"

if [ $DRY = 0 ]; then
  cap system.txt "echo hwdump done; date -u"
  tar -czf "$OUT.tar.gz" -C "$(dirname "$OUT")" "$(basename "$OUT")" && say "$OUT.tar.gz"
fi
