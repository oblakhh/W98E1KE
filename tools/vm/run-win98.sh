#!/bin/sh
# SPDX-License-Identifier: MIT
# run-win98.sh - start the Windows 98 SE VM (docs/development.md "Starting the VM").
#
#   tools/vm/run-win98.sh            # in the foreground (cycle.sh starts it with setsid)
#
# The machine: i440FX (-machine pc) with KVM, one vCPU, -cpu $VM_CPU, $MEM MB,
# QEMU's standard VGA, IDE disks C: ($DISK) and D: ($TRANSFER), an empty CD
# drive (ide1-cd1), UHCI, PS/2 keyboard and mouse.
#   NIC 1, the control card: PCnet at 00:03.0 with MAC 52:54:00:12:34:56 (keep
#     the slot and address the guest's PCnet was installed with: another slot
#     is a new device to Windows, without TCP/IP), on user network
#     10.0.2.0/24. 127.0.0.1:$AGENT_PORT on the host is forwarded to the
#     guest's RCAGENT (TCP 9898), whose connections come from 10.0.2.2.
#   NIC 2, the device under test: QEMU's e1000e (82574L) at 00:04.0, MAC
#     $DUT_MAC, on its own user network 10.0.3.0/24 (DHCP, DNS), with the host
#     services of tools/vm/services.sh at $SVC_GUEST (vm.conf's svc_fwd:
#     ports 139, 21 and 80 through guestfwd and socat). VM_DUT_NET adds
#     options to its -netdev, e.g. ",guestfwd=...".
#   VM_CTL_SERVICES=1 (test only): the same services on the control network
#     too, at 10.0.2.4, to try the test tools without the driver
#     (docs/testing.md "Trying the tools without the driver").
# Logs: COM1 -> $SERIAL, port 0xE9 (debugcon) -> $DEBUGCON. QEMU truncates
# both at start. Monitor: $MON (vmctl.py). QEMU's pid: $VM_DIR/qemu.pid.
#
# VM_DISPLAY: QEMU -display, default none (screenshots through vmctl.py shot).
#   gtk opens a window (click in to grab keyboard and mouse, Ctrl+Alt+G back).
# VM_CD=<iso>: a CD image in the drive from the start.
# VM_GDB=<port>: QEMU's gdb stub on 127.0.0.1:<port>.
# VM_DUT_PCAP=<file>: every frame of the e1000e's network into a pcap file
#   (QEMU's filter-dump): the evidence for traffic the user network drops,
#   such as NetBEUI's (docs/testing.md "NetBEUI beside TCP/IP").
# VM_DUT=0: no e1000e (NIC 2 left out), e.g. while the VM stands in as a
#   second Windows PC on the LAN.
# VM_LAN_TAP=/dev/tapN with VM_LAN_MAC=<the macvtap's MAC>: NIC 3, a second
#   PCnet at 00:05.0 on a macvtap of a host interface, i.e. on the host's
#   LAN as a machine of its own (docs/development.md "The VM on the LAN"). QEMU gets
#   the tap as fd 3 and the guest card must have the macvtap's MAC. The host
#   cannot reach the guest through a macvtap. VM_LAN_PCAP=<file>: that
#   card's frames into a pcap file (filter-dump).
#
# Refuses while a QEMU on $DISK runs: a second one would replace the
# monitor socket of the first.
. "$(dirname "$0")/vm.conf"
if pid=$(pgrep -f "qemu-system.*file=$DISK" | head -1) && [ -n "$pid" ]; then
  echo "run-win98.sh: the VM is already running on $DISK (pid $pid), stop it first" >&2
  exit 1
fi
for f in "$DISK" "$TRANSFER"; do
  [ -f "$f" ] || { echo "run-win98.sh: no $f (tools/vm/make-vm.sh)" >&2; exit 1; }
done
case "$AGENT_PORT" in ''|*[!0-9]*) echo "run-win98.sh: AGENT_PORT must be a port number" >&2; exit 1 ;; esac
if ss -Hltn "sport = :$AGENT_PORT" 2>/dev/null | grep -q .; then
  echo "run-win98.sh: port $AGENT_PORT is in use on the host (VM_AGENT_PORT)" >&2; exit 1
fi

CD="-drive if=ide,index=3,media=cdrom"
if [ -n "${VM_CD:-}" ]; then
  [ -f "$VM_CD" ] || { echo "run-win98.sh: no CD image $VM_CD" >&2; exit 1; }
  # through a link: QEMU's -drive takes no commas in a file name
  ln -sf "$(realpath "$VM_CD")" "$VM_DIR/cd.iso"
  CD="-drive file=$VM_DIR/cd.iso,format=raw,if=ide,index=3,media=cdrom,readonly=on"
fi
GDB=""
[ -n "${VM_GDB:-}" ] && GDB="-gdb tcp:127.0.0.1:$VM_GDB"
# the services' forwards: one -netdev option string each, kept whole (they hold spaces)
case "$SVC_DIR" in *[,\ \']*) echo "run-win98.sh: SVC_DIR ($SVC_DIR) must not contain a comma, a space or a quote" >&2; exit 1 ;; esac
command -v socat > /dev/null || echo "run-win98.sh: no socat on the host: the services' forwards will not work" >&2
mkdir -p "$SVC_DIR"
CTL_NET="user,id=ctl,net=10.0.2.0/24,hostfwd=tcp:127.0.0.1:$AGENT_PORT-:9898"
[ -n "${VM_CTL_SERVICES:-}" ] && CTL_NET="$CTL_NET$(svc_fwd 10.0.2.4)"
DUMP=""
[ -n "${VM_DUT_PCAP:-}" ] && DUMP="-object filter-dump,id=dutdump,netdev=dut,file=$VM_DUT_PCAP"
DUT_NET="user,id=dut,net=10.0.3.0/24$(svc_fwd "$SVC_GUEST")${VM_DUT_NET:-}"
# NIC 2 as positional parameters ($DUT_NET holds spaces); none with VM_DUT=0
case "${VM_DUT:-1}" in
  0) set -- ;;
  1) set -- -device e1000e,netdev=dut,addr=04,mac="$DUT_MAC" -netdev "$DUT_NET" $DUMP ;;
  *) echo "run-win98.sh: VM_DUT must be 0 or 1" >&2; exit 1 ;;
esac
LAN=""
if [ -n "${VM_LAN_TAP:-}" ]; then
  [ -c "$VM_LAN_TAP" ] && [ -r "$VM_LAN_TAP" ] && [ -w "$VM_LAN_TAP" ] ||
    { echo "run-win98.sh: VM_LAN_TAP $VM_LAN_TAP is not a tap device this user can open" >&2; exit 1; }
  case "${VM_LAN_MAC:-}" in
    [0-9a-fA-F][0-9a-fA-F]:[0-9a-fA-F][0-9a-fA-F]:[0-9a-fA-F][0-9a-fA-F]:[0-9a-fA-F][0-9a-fA-F]:[0-9a-fA-F][0-9a-fA-F]:[0-9a-fA-F][0-9a-fA-F]) ;;
    *) echo "run-win98.sh: VM_LAN_TAP needs VM_LAN_MAC, the macvtap's MAC (cat /sys/class/net/IF/address)" >&2; exit 1 ;;
  esac
  LAN="-device pcnet,netdev=lan,addr=05,mac=$VM_LAN_MAC -netdev tap,id=lan,fd=3"
  [ -n "${VM_LAN_PCAP:-}" ] && LAN="$LAN -object filter-dump,id=landump,netdev=lan,file=$VM_LAN_PCAP"
fi

rm -f "$MON"
# fd 3: the LAN tap when VM_LAN_TAP is set (QEMU's -netdev tap,fd=3), else nothing
if [ -n "$LAN" ]; then exec 3<> "$VM_LAN_TAP"; fi
exec qemu-system-x86_64 -name w98e1ke -pidfile "$VM_DIR/qemu.pid" \
  -machine pc,accel=kvm -cpu "$VM_CPU" -smp 1 -m "$MEM" -rtc base=localtime \
  -vga std -usb \
  -drive file="$DISK",format=qcow2,if=ide,index=0 \
  -drive file="$TRANSFER",format=raw,if=ide,index=1 \
  $CD \
  -device pcnet,netdev=ctl,addr=03,mac=52:54:00:12:34:56 \
  -netdev "$CTL_NET" \
  "$@" \
  $LAN \
  -serial file:"$SERIAL" -debugcon file:"$DEBUGCON" \
  -monitor unix:"$MON",server,nowait \
  -display "${VM_DISPLAY:-none}" $GDB
