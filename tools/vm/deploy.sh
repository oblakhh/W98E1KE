#!/bin/sh
# SPDX-License-Identifier: MIT
# deploy.sh - put the current build on the transfer disk as D:\E1K
# (docs/development.md "Deploying a build").
#
#   tools/vm/deploy.sh
#
# Gathers the driver from build/win98/ (*.sys) and the install files from
# install/ (*.inf, *.bat, *.reg, *.txt) into $DEPLOY/E1K under upper-case
# 8.3 names, then, with the VM off, replaces D:\E1K on $TRANSFER with it.
# While the VM runs it stops after staging: a running Windows caches D:'s
# directory, and a write from the host under it corrupts what it sees.
# Refuses an INF, BAT or REG file with a line without CR (Windows 98 needs
# CR LF; COMMAND.COM silently runs nothing of a batch file without), a name
# that is not 8.3, and a build without a .sys file.
set -e
. "$(dirname "$0")/vm.conf"
cd "$REPO"
export MTOOLS_SKIP_CHECK=1
STAGE=$DEPLOY/E1K
rm -rf "$STAGE"; mkdir -p "$STAGE"
n=0; sys=0
for f in build/win98/*.sys build/win98/*.SYS \
         install/*.inf install/*.INF install/*.bat install/*.BAT \
         install/*.reg install/*.REG install/*.txt install/*.TXT; do
  [ -f "$f" ] || continue
  b=$(basename "$f" | tr a-z A-Z)
  if ! printf '%s\n' "$b" | grep -Eq '^[A-Z0-9_~!#$%&@^-]{1,8}(\.[A-Z0-9_~!#$%&@^-]{1,3})?$'; then
    echo "deploy.sh: $f is not an 8.3 name" >&2; exit 1
  fi
  case "$b" in
    *.INF|*.BAT|*.REG)
      if [ "$(grep -c "$(printf '\r')\$" "$f")" -ne "$(wc -l < "$f")" ]; then
        printf '%s\n' "deploy.sh: $f has lines without CR (Windows 98 needs CR LF): sed -i 's/\\r*\$/\\r/' $f" >&2; exit 1
      fi ;;
    *.SYS) sys=$((sys + 1)) ;;
  esac
  cp "$f" "$STAGE/$b"; n=$((n + 1))
done
[ "$sys" -gt 0 ] || { echo "deploy.sh: no driver (.sys) in build/win98: build first" >&2; exit 1; }
echo "deploy.sh: $n files staged in $STAGE"
if pgrep -f "qemu-system.*file=$DISK" > /dev/null; then
  echo "deploy.sh: the VM is running: D: not written (shut it down, or tools/vm/cycle.sh)" >&2; exit 1
fi
mdeltree -i "$TRANSFER_MT" ::/E1K 2> /dev/null || true
mmd -i "$TRANSFER_MT" ::/E1K
mcopy -o -i "$TRANSFER_MT" "$STAGE"/* ::/E1K/
echo "deploy.sh: D:\\E1K written:"
mdir -b -i "$TRANSFER_MT" ::/E1K
