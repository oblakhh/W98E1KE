#!/bin/sh
# SPDX-License-Identifier: MIT
# services.sh - the host services of the e1000e's test network
# (docs/development.md "The test network"): SMB, FTP, HTTP and the nettest server,
# all on 127.0.0.1, reached from the guest at $SVC_GUEST (10.0.3.4) through
# the forwards run-win98.sh sets up (SMB, FTP, HTTP), or at the gateway
# 10.0.3.2 at the host's port number (nettest, FTP passive, HTTP).
# For a real PC on a LAN (docs/testing.md "The suite on a LAN"): VM_SVC_BIND=ADDR (an
# address of the host's LAN interface) and SVC_NET=lan put every service on
# ADDR instead, FTP's active mode connects to the client directly and its
# passive answers name ADDR; this set does not listen on 127.0.0.1. Its files
# and state are in $OUT/svc-ADDR (SVC_ROOT, vm.conf), so the VM's set on
# 127.0.0.1 and a LAN set run side by side, each started, probed and stopped
# with its own VM_SVC_BIND. A port is refused only when something listens on
# it at the same address (or at a wildcard address). Only when asked: the
# services have no authentication.
#
#   tools/vm/services.sh start [--size MB]   # start what is not running; MB: the test file (default 100)
#   tools/vm/services.sh stop
#   tools/vm/services.sh status              # pids, and a probe of each from the host; exit 0 when all answer
#   tools/vm/services.sh fwd [ADDR]          # the -netdev options run-win98.sh adds (svc_fwd in vm.conf)
#
# Ports: vm.conf (SVC_BASE, default 13000):
#   smb      $SVC_BIND:$SMB_PORT  smbd with $SVC_DIR/smb/smb.conf (from smb.conf.in), share SUITE = $SVC_ROOT/share
#   ftp      $SVC_BIND:$FTP_PORT  tools/linux/ftpd.py, root $SVC_ROOT/ftp, passive ports $FTP_PASV;
#            active mode through hostfwd_add on the VM's monitor $MON, on netdev
#            dut (SVC_NET=ctl: ctl, for the test-only services on the PCnet;
#            SVC_NET=lan: none, the client is reached directly)
#   http     $SVC_BIND:$HTTP_PORT python3 -m http.server, root $SVC_ROOT/www
#   nettest  $SVC_BIND:$NETTEST_PORT TCP and UDP, tools/linux/nettest.py server
# Files ($SVC_ROOT: $OUT for 127.0.0.1, vm.conf svc_paths):
# testdata/TESTDATA.BIN (random, MB MiB) and TESTDATA.SUM (its bytes,
# CRC-32 and SHA-256), linked into share/, ftp/ and www/; share/SUITE20M.BIN
# (its first 20 MiB, for the DOS box) and SUITE20M.SUM; uploads go to
# share/UP and ftp/UP. Logs and pid files: $SVC_DIR (the forwards' socat
# errors: $SVC_DIR/fwd.log). The services run detached until `stop`, also
# after the VM is shut down.
. "$(dirname "$0")/vm.conf"
set -e
D=$(cd "$(dirname "$0")" && pwd)
L=$REPO/tools/linux
DATA=$SVC_ROOT/testdata

pid_of() { [ -f "$SVC_DIR/$1.pid" ] && p=$(cat "$SVC_DIR/$1.pid") && kill -0 "$p" 2> /dev/null && echo "$p"; }

# port_busy PORT: something listens on TCP PORT at $SVC_BIND or at a wildcard
# address (which takes every address); a listener on another address of the
# host (the VM's set on 127.0.0.1 beside a LAN set) is no conflict
port_busy() {
  ss -Hltn "sport = :$1" 2> /dev/null | awk -v a="$SVC_BIND" -v p="$1" '
    { l = $4; sub(/%[A-Za-z0-9_.-]*/, "", l)
      if (l == a ":" p || l == "0.0.0.0:" p || l == "*:" p || l == "[::]:" p || l == "[::ffff:" a "]:" p || a == "0.0.0.0") f = 1 }
    END { exit !f }'
}

# start NAME PORT CMD...: detached (own session), pid in $SVC_DIR/NAME.pid, output in $SVC_DIR/NAME.out
launch() {
  name=$1; port=$2; shift 2
  if p=$(pid_of "$name"); then echo "services.sh: $name runs (pid $p)"; return 0; fi
  if port_busy "$port"; then echo "services.sh: $name: port $port is taken at $SVC_BIND by another program" >&2; return 1; fi
  # descriptors 3-9 closed: a caller's VM lock (flock tmp/vm.lock CMD, or
  # testing.md 4.1's fd 9) must not stay held by a long-lived service; dash
  # takes only one-digit descriptors in a redirection ("exec 10>&-" runs a
  # command named 10)
  setsid sh -c 'for fd in 3 4 5 6 7 8 9; do eval "exec $fd>&-"; done
    echo $$ > "$0"; exec "$@"' "$SVC_DIR/$name.pid" "$@" > "$SVC_DIR/$name.out" 2>&1 < /dev/null &
  i=0; while ! port_busy "$port" && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
  if port_busy "$port"; then
    echo "services.sh: $name started (pid $(cat "$SVC_DIR/$name.pid"), $SVC_BIND:$port)"
  else
    echo "services.sh: $name did not start; $SVC_DIR/$name.out:" >&2; tail -5 "$SVC_DIR/$name.out" >&2; return 1
  fi
}

guest_side_addr() { if [ "${SVC_NET:-dut}" = lan ]; then echo "$SVC_BIND"; else echo "$SVC_GUEST"; fi; }

make_data() {
  mb=$1
  mkdir -p "$DATA" "$SVC_ROOT/share/UP" "$SVC_ROOT/ftp/UP" "$SVC_ROOT/www"
  want=$((mb * 1048576))
  if [ ! -f "$DATA/TESTDATA.BIN" ] || [ "$(stat -c %s "$DATA/TESTDATA.BIN")" -ne "$want" ] || [ ! -s "$DATA/TESTDATA.SUM" ]; then
    echo "services.sh: writing $DATA/TESTDATA.BIN ($mb MiB of random bytes)"
    head -c "$want" /dev/urandom > "$DATA/TESTDATA.BIN"
    python3 -I -c 'import hashlib,sys,zlib
c=0; h=hashlib.sha256(); n=0
with open(sys.argv[1], "rb") as f:
    while True:
        b = f.read(1 << 20)
        if not b: break
        c = zlib.crc32(b, c); h.update(b); n += len(b)
print("bytes=%d crc32=%08X sha256=%s" % (n, c, h.hexdigest()))' "$DATA/TESTDATA.BIN" > "$DATA/TESTDATA.SUM"
  fi
  # the DOS box's file (docs/testing.md "The network in a DOS box"): the test file's first 20 MiB, on the share only
  if [ ! -f "$SVC_ROOT/share/SUITE20M.BIN" ] || [ "$SVC_ROOT/share/SUITE20M.BIN" -ot "$DATA/TESTDATA.BIN" ] ||
     [ ! -s "$SVC_ROOT/share/SUITE20M.SUM" ] || [ "$SVC_ROOT/share/SUITE20M.SUM" -ot "$SVC_ROOT/share/SUITE20M.BIN" ]; then
    head -c 20971520 "$DATA/TESTDATA.BIN" > "$SVC_ROOT/share/SUITE20M.BIN"
    python3 -I -c 'import sys,zlib
d=open(sys.argv[1], "rb").read()
print("bytes=%d crc32=%08X" % (len(d), zlib.crc32(d)))' "$SVC_ROOT/share/SUITE20M.BIN" > "$SVC_ROOT/share/SUITE20M.SUM"
  fi
  for d in share ftp www; do
    ln -f "$DATA/TESTDATA.BIN" "$SVC_ROOT/$d/TESTDATA.BIN"
    ln -f "$DATA/TESTDATA.SUM" "$SVC_ROOT/$d/TESTDATA.SUM"
  done
  cat > "$SVC_ROOT/www/index.html" <<EOF
<html>
<head><title>W98E1KE network suite</title></head>
<body>
<h1>W98E1KE network suite</h1>
<p>This page came from the host's test web server over the
network under test ($(guest_side_addr), port 80).</p>
<p><a href="TESTDATA.BIN">TESTDATA.BIN</a>: $(cat "$DATA/TESTDATA.SUM")</p>
</body>
</html>
EOF
}

start() {
  mb=100
  [ "${1:-}" = --size ] && mb=$2
  command -v smbd > /dev/null || { echo "services.sh: no smbd (apt install samba)" >&2; exit 1; }
  command -v socat > /dev/null || echo "services.sh: no socat (apt install socat): the guest cannot reach SMB, FTP and HTTP" >&2
  S=$SVC_DIR/smb
  mkdir -p "$SVC_DIR" "$S/private" "$S/lock" "$S/state" "$S/cache" "$S/ncalrpc"
  chmod 700 "$S/private"
  make_data "$mb"
  case "${SVC_NET:-dut}" in
    lan) [ "$SVC_BIND" != 127.0.0.1 ] || { echo "services.sh: SVC_NET=lan needs VM_SVC_BIND, the host's LAN address" >&2; exit 1; } ;;
    *) [ "$SVC_BIND" = 127.0.0.1 ] || { echo "services.sh: VM_SVC_BIND=$SVC_BIND needs SVC_NET=lan (the VM reaches only 127.0.0.1)" >&2; exit 1; } ;;
  esac
  sed -e "s#@SMB_PORT@#$SMB_PORT#g" -e "s#@USER@#$(id -un)#g" -e "s#@DIR@#$S#g" -e "s#@BIND@#$SVC_BIND#g" \
      -e "s#@SHARE@#$SVC_ROOT/share#g" "$D/smb.conf.in" > "$S/smb.conf"
  launch smb "$SMB_PORT" smbd --foreground --no-process-group -s "$S/smb.conf"
  # active-mode data connections through hostfwd_add on the VM's monitor
  # (ftpd.py); on a LAN straight to the client
  case "${SVC_NET:-dut}" in
    ctl) fnet=ctl; set -- --pasv-addr 10.0.2.2 --hostfwd-mon "$MON" --hostfwd-netdev ctl ;;
    lan) fnet=lan:$SVC_BIND; set -- --pasv-addr "$SVC_BIND" ;;
    *) fnet=dut; set -- --pasv-addr 10.0.3.2 --hostfwd-mon "$MON" --hostfwd-netdev dut ;;
  esac
  launch ftp "$FTP_PORT" python3 -I "$L/ftpd.py" --root "$SVC_ROOT/ftp" --bind "$SVC_BIND" --port "$FTP_PORT" \
      --pasv-ports "$FTP_PASV" --log "$SVC_DIR/ftp.log" "$@"
  [ -n "$(pid_of ftp)" ] && ps -o args= -p "$(pid_of ftp)" | grep -q -- "--bind $SVC_BIND .*$*\$" && echo "$fnet" > "$SVC_DIR/net"
  launch http "$HTTP_PORT" python3 -I -m http.server --bind "$SVC_BIND" --directory "$SVC_ROOT/www" "$HTTP_PORT"
  launch nettest "$NETTEST_PORT" python3 -I "$L/nettest.py" server --bind "$SVC_BIND" --port "$NETTEST_PORT" --log "$SVC_DIR/nettest.log"
}

stop() {
  for s in smb ftp http nettest; do
    if p=$(pid_of $s); then
      kill "$p"
      i=0; while kill -0 "$p" 2> /dev/null && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
      if kill -0 "$p" 2> /dev/null; then echo "services.sh: $s (pid $p) did not stop" >&2; continue; fi
      echo "services.sh: $s stopped (pid $p)"
    fi
    rm -f "$SVC_DIR/$s.pid"
  done
}

status() {
  bad=0
  for s in smb:$SMB_PORT ftp:$FTP_PORT http:$HTTP_PORT nettest:$NETTEST_PORT; do
    n=${s%%:*}; port=${s#*:}
    if p=$(pid_of "$n"); then
      printf 'services.sh: %-8s pid %-8s ' "$n" "$p"
      python3 -I "$L/svcprobe.py" "$n" "$port" "$SVC_BIND" || bad=1
    else
      printf 'services.sh: %-8s not running (%s:%s)\n' "$n" "$SVC_BIND" "$port"; bad=1
    fi
  done
  [ -f "$DATA/TESTDATA.SUM" ] && echo "services.sh: TESTDATA.BIN $(cat "$DATA/TESTDATA.SUM")"
  [ -f "$SVC_ROOT/share/SUITE20M.SUM" ] && echo "services.sh: share/SUITE20M.BIN $(cat "$SVC_ROOT/share/SUITE20M.SUM")"
  if [ "${SVC_NET:-dut}" = lan ]; then
    echo "services.sh: client side: $SVC_BIND (SMB $SMB_PORT as E1KHOST, 139 only through a redirect, FTP $FTP_PORT, passive $FTP_PASV, HTTP $HTTP_PORT, nettest $NETTEST_PORT TCP+UDP)"
  else
    echo "services.sh: guest side: $SVC_GUEST (SMB 139 as E1KHOST, FTP 21, HTTP 80); gateway 10.0.3.2 (FTP passive $FTP_PASV, HTTP $HTTP_PORT, nettest $NETTEST_PORT TCP+UDP)"
  fi
  return $bad
}

case "${1:-}" in
  start) shift; start "$@" ;;
  stop) stop ;;
  status) status ;;
  fwd) svc_fwd "${2:-$SVC_GUEST}"; echo ;;
  *) sed -n '2,/^\. /p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//'; exit 2 ;;
esac
