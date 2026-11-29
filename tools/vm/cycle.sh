#!/bin/sh
# SPDX-License-Identifier: MIT
# cycle.sh - restart the VM with the current build (docs/development.md
# "The dev loop"): clean shutdown, deploy, boot, wait for the desktop.
#
#   tools/vm/cycle.sh [--no-deploy]
#
# 1. stop.sh when the VM runs (a guest that does not shut down stops the
#    script; nothing is killed).
# 2. deploy.sh: build/win98 and install/ to D:\E1K (skipped with --no-deploy).
# 3. run-win98.sh in the background (setsid), QEMU's output in $OUT/vm.out.
# 4. While the screen is in text mode during the first 25 s, "2" and Enter
#    pick "Logged (\BOOTLOG.TXT)" in the startup menu (it is the default after
#    2 s, this covers a boot after an unclean stop, where Windows offers Safe
#    mode instead).
# 5. Waits up to 240 s for RCAGENT to answer and for Explorer and Systray to
#    run, then 15 s more for the desktop to settle: keys sent while Explorer
#    starts can leave the shell hung.
# Exit 0 when the desktop is up.
. "$(dirname "$0")/vm.conf"
export RCAGENT_KEY_FILE
D=$(dirname "$0")
V="python3 $D/vmctl.py --sock $MON"
"$D/stop.sh" || exit 1
if [ "${1:-}" != --no-deploy ]; then "$D/deploy.sh" || exit 1; fi
mkdir -p "$OUT"
rm -f "$VM_DIR/qemu.pid"
setsid "$D/run-win98.sh" > "$OUT/vm.out" 2>&1 < /dev/null &
t0=$(date +%s)
i=0; while [ ! -S "$MON" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
[ -S "$MON" ] || { echo "cycle.sh: QEMU did not start:"; tail -5 "$OUT/vm.out"; exit 1; }
while [ $(( $(date +%s) - t0 )) -lt 25 ]; do
  $V shot "$OUT/boot.png" > /dev/null 2>&1
  if python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); sys.exit(0 if struct.unpack('>II', d[16:24]) == (720, 400) else 1)" "$OUT/boot.png" 2> /dev/null; then
    $V keys 2 ret > /dev/null 2>&1
  fi
  sleep 1.5
done
ok=0
while [ $(( $(date +%s) - t0 )) -lt 240 ]; do
  if $RCREMOTE --timeout 5 ps 2> /dev/null | grep -q 'SYSTRAY.EXE'; then ok=1; break; fi
  sleep 3
done
[ $ok = 1 ] || { echo "cycle.sh: no desktop after 240 s (see $V shot x.png)"; exit 1; }
sleep 15
echo "cycle.sh: desktop up $(( $(date +%s) - t0 )) s after the start"
