#!/bin/sh
# SPDX-License-Identifier: MIT
# run-stock.sh - start the stock Windows 98 SE VM: a Windows 98 SE installed
# from its own CD, with QEMU's e1000e as its only network card
# (docs/development.md "A VM installed from the CD").
#
#   tools/vm/run-stock.sh            # in the foreground, from C:
#   STOCK_BOOT=d tools/vm/run-stock.sh   # from the CD (Setup)
#
# The machine is the development VM's (run-win98.sh) without the control card
# and the transfer disk: i440FX with KVM, one vCPU, -cpu $VM_CPU, $MEM MB,
# QEMU's standard VGA, UHCI, PS/2 keyboard and mouse, C: on the primary
# master, the CD drive on the secondary master, the floppy drive A:.
#   The only NIC: QEMU's e1000e (82574L) at 00:04.0, MAC $DUT_MAC, on user
#   network 10.0.3.0/24 with the services' forwards at $SVC_GUEST, as the
#   development VM's device under test (services.sh serves them).
# No RCAGENT: the guest has no network until the driver is in. It is driven
# through the monitor only (vmctl.py --sock $STOCK_DIR/mon.sock).
#
# STOCK_DIR: the VM's directory (default ~/win98-stock): stock.qcow2 (C:),
#   win98se.iso (the CD, your own image or a link to it), mon.sock,
#   serial.log, debugcon.log, qemu.pid.
# STOCK_CD=<iso>: another CD image. STOCK_CD=none: an empty drive.
# STOCK_FDA=<img>: a 1.44 MB floppy image in A: (the kit).
# STOCK_BOOT=d: boot from the CD first (Setup), default c.
# STOCK_ACCEL=tcg: QEMU's emulator instead of KVM.
# VM_DISPLAY: QEMU -display, default none.
. "$(dirname "$0")/vm.conf"
STOCK_DIR=${STOCK_DIR:-$HOME/win98-stock}
SDISK=$STOCK_DIR/stock.qcow2
SMON=$STOCK_DIR/mon.sock
if pid=$(pgrep -f "qemu-system.*file=$SDISK" | head -1) && [ -n "$pid" ]; then
  echo "run-stock.sh: the stock VM is already running (pid $pid)" >&2; exit 1
fi
[ -f "$SDISK" ] || { echo "run-stock.sh: no $SDISK (qemu-img create -f qcow2 $SDISK 4G)" >&2; exit 1; }
CDIMG=${STOCK_CD:-$STOCK_DIR/win98se.iso}
CD="-drive if=ide,index=2,media=cdrom"
if [ "$CDIMG" != none ]; then
  [ -e "$CDIMG" ] || { echo "run-stock.sh: no CD image $CDIMG" >&2; exit 1; }
  # through a link: QEMU's -drive takes no commas and spaces are awkward
  [ "$CDIMG" = "$STOCK_DIR/win98se.iso" ] || ln -sf "$(realpath "$CDIMG")" "$STOCK_DIR/cd.iso"
  [ "$CDIMG" = "$STOCK_DIR/win98se.iso" ] || CDIMG=$STOCK_DIR/cd.iso
  CD="-drive file=$CDIMG,format=raw,if=ide,index=2,media=cdrom,readonly=on"
fi
FDA=""
if [ -n "${STOCK_FDA:-}" ]; then
  [ -f "$STOCK_FDA" ] || { echo "run-stock.sh: no floppy image $STOCK_FDA" >&2; exit 1; }
  FDA="-drive file=$STOCK_FDA,format=raw,if=floppy,index=0"
fi
case "${STOCK_BOOT:-c}" in c) BOOT="order=c,menu=off" ;; d) BOOT="order=dc,menu=off" ;;
  *) echo "run-stock.sh: STOCK_BOOT must be c or d" >&2; exit 1 ;; esac
case "${STOCK_ACCEL:-kvm}" in kvm|tcg) ;; *) echo "run-stock.sh: STOCK_ACCEL must be kvm or tcg" >&2; exit 1 ;; esac
case "$SVC_DIR" in *[,\ \']*) echo "run-stock.sh: SVC_DIR ($SVC_DIR) must not contain a comma, a space or a quote" >&2; exit 1 ;; esac
mkdir -p "$SVC_DIR"
DUT_NET="user,id=dut,net=10.0.3.0/24$(svc_fwd "$SVC_GUEST")"
rm -f "$SMON"
exec qemu-system-x86_64 -name w98stock -pidfile "$STOCK_DIR/qemu.pid" \
  -machine pc,accel="${STOCK_ACCEL:-kvm}" -cpu "$VM_CPU" -smp 1 -m "$MEM" -rtc base=localtime \
  -vga std -usb \
  -drive file="$SDISK",format=qcow2,if=ide,index=0 \
  $CD $FDA -boot "$BOOT" \
  -device e1000e,netdev=dut,addr=04,mac="$DUT_MAC" -netdev "$DUT_NET" \
  -serial file:"$STOCK_DIR/serial.log" -debugcon file:"$STOCK_DIR/debugcon.log" \
  -monitor unix:"$SMON",server,nowait \
  -display "${VM_DISPLAY:-none}"
