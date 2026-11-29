#!/bin/sh
# SPDX-License-Identifier: MIT
# stop.sh - shut the VM's Windows down cleanly and wait for QEMU to exit
# (docs/development.md "Shutting down and snapshots").
#
#   tools/vm/stop.sh [SECS]       # default: wait up to 150 s
#
# Through RCAGENT (`poweroff`) when it answers, else Start > Shut Down >
# Shut down through the monitor's keyboard (the desktop must have the focus:
# no open dialog). Windows powers the machine off and QEMU exits. Exit 1 when
# QEMU still runs after SECS; then look at `vmctl.py shot`, and only as the
# last resort `vmctl.py hmp quit` (an unclean stop: ScanDisk at the next boot).
# Touches only the QEMU running on $DISK.
. "$(dirname "$0")/vm.conf"
export RCAGENT_KEY_FILE
running() { pgrep -f "qemu-system.*file=$DISK" > /dev/null; }
running || { echo "stop.sh: the VM is not running"; exit 0; }
if $RCREMOTE --timeout 10 poweroff > /dev/null 2>&1; then
  how=rcagent
else
  how=keyboard
  V="python3 $(dirname "$0")/vmctl.py --sock $MON"
  $V keys ctrl-esc u > /dev/null; sleep 3; $V keys alt-s ret > /dev/null
fi
t0=$(date +%s)
while running && [ $(( $(date +%s) - t0 )) -lt "${1:-150}" ]; do sleep 2; done
if running; then echo "stop.sh: QEMU still runs $(( $(date +%s) - t0 )) s after the shutdown ($how)" >&2; exit 1; fi
echo "stop.sh: Windows shut down ($how), QEMU exited after $(( $(date +%s) - t0 )) s"
