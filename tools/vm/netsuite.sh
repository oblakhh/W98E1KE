#!/bin/sh
# SPDX-License-Identifier: MIT
# netsuite.sh - the network suite (docs/testing.md "The network suite"): the
# automated network tests, run in the guest through RCAGENT against the host
# services of the test network.
#
#   tools/vm/netsuite.sh [--net dut|ctl|lan] [--steps LIST] [--size MB] [--ping-count N]
#                  [--rtt-count N] [--soak MINUTES] [--out DIR]
#                  [--config FILE] [--services IP] [--target IP] [--mac MAC]
#                  [--dhcp-server IP|any] [--subnet PREFIX] [--smb-name NAME]
#                  [--http-port N] [--ftp-port N] [--nettest-port N]
#                  [--agent HOST[:PORT]] [--no-services] [--no-smb]
#
# Needs: the VM at the desktop with RCAGENT (cycle.sh), the services
# (services.sh start; started here when they are not running), the build
# of NETTEST.EXE (make tools). It takes no lock: when several sessions share
# the VM, run it inside their lock.
#
# Steps (--steps, comma-separated; default dhcp,ping,http,ftp,smb,nettest):
#   dhcp     WINIPCFG /ALL /BATCH: the card has a DHCP lease in the network
#   ping     PING -n N (default 1000) to the gateway: 0 lost
#   http     NETTEST get /TESTDATA.BIN through port 80: status 200, CRC-32 equal
#   ftp      FTP.EXE -s: get TESTDATA.BIN and put it back (active mode):
#            the guest's copy (NETTEST sum) and the upload (host) have its CRC
#   smb      NET USE Z: \\E1KHOST\SUITE (C:\WINDOWS\LMHOSTS written with #PRE
#            entries and NBTSTAT -R: NET USE by IP address fails with error
#            53), COPY both ways, NET USE /DELETE: CRCs equal
#   nettest  NETTEST up and down (MB MiB each, bound to the card's address)
#            and rtt (N probes, default 1000) against the gateway
#   ie       Internet Explorer on http://SVC/, a screenshot after 20 s, closed
#            (not judged: the screenshot is for the record)
#   soak     with --soak MINUTES: rounds of http, ftp, smb, nettest up/down
#            for MINUTES, with a PING and a NETTEST rtt running beside them
#            in the background; every transfer must check out, 0 pings lost
# --net dut (default): the e1000e (services 10.0.3.4, gateway 10.0.3.2).
# --net ctl: the PCnet (10.0.2.4, 10.0.2.2), only to try the tools without
# the driver. The VM must have been started with VM_CTL_SERVICES=1, and the
# services are restarted with SVC_NET=ctl when they run for the other net.
# --net lan: a real PC on a LAN (docs/testing.md "The suite on a LAN"). Needs
# --services, --target and --mac (or a --config file that sets them).
# --size MB: the test file (default 100, services.sh rewrites it when the
# size differs).
#
# The addresses (defaults: those of --net dut and ctl):
#   --services IP     where the guest finds SMB (139), FTP and HTTP
#   --target IP       the ping target and the nettest server
#   --mac MAC         the card under test, to find its lease in WINIPCFG
#   --dhcp-server IP  the lease's DHCP server (default the target, any: not checked)
#   --subnet PREFIX   the lease's first three octets with the dot ("192.168.1.",
#                     default the target's)
#   --smb-name NAME   the services' NetBIOS name, written into LMHOSTS (E1KHOST)
#   --http-port N, --ftp-port N, --nettest-port N: the ports the guest uses
#                     (80, 21, $NETTEST_PORT), SMB is always 139
#   --agent HOST[:PORT]: RCAGENT (default 127.0.0.1:$AGENT_PORT, the VM's forward,
#                     on a real PC it listens on 9898)
#   --no-services     leave the host services alone (started elsewhere)
#   --no-smb          the soak's rounds without SMB (a LAN host without the
#                     port 139 redirect, docs/testing.md "The suite on a LAN")
#   --config FILE     a shell file setting SUITE_NET, SUITE_SERVICES, SUITE_TARGET,
#                     SUITE_MAC, SUITE_DHCP_SERVER, SUITE_SUBNET, SUITE_SMB_NAME,
#                     SUITE_HTTP_PORT, SUITE_FTP_PORT, SUITE_NETTEST_PORT, SUITE_AGENT,
#                     SUITE_SERVICES_BIND (the services' host address,
#                     VM_SVC_BIND; default --services), SUITE_NO_SERVICES=1,
#                     SUITE_NO_SMB=1.
#                     Options after it override it
# With --net lan the services are started bound to SUITE_SERVICES_BIND (or
# --services) with SVC_NET=lan (services.sh), and the driver's log is fetched
# with E1KLOG.EXE through RCAGENT instead of copied from $DEBUGCON.
#
# Results: DIR (default $OUT/suite/<date>-<time>-<net>): one log per step,
# summary.txt with one line per step ("step=NAME result=ok|fail ...") and
# the last line "suite result=ok|fail". The driver's log ($DEBUGCON) is copied
# there at the end. Exit 0 when every step passed.
. "$(dirname "$0")/vm.conf"
export RCAGENT_KEY_FILE
D=$(cd "$(dirname "$0")" && pwd)
R="$D/remote.sh"
NET= STEPS=dhcp,ping,http,ftp,smb,nettest SIZE=100 PINGS=1000 RTTS=1000 SOAK=0 RES=
while [ $# -gt 0 ]; do
  case "$1" in
    --config) [ -f "$2" ] || { echo "netsuite.sh: no config file $2" >&2; exit 2; }
              . "$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"; shift 2 ;;
    --services) SUITE_SERVICES=$2; shift 2 ;;
    --target) SUITE_TARGET=$2; shift 2 ;;
    --mac) SUITE_MAC=$2; shift 2 ;;
    --dhcp-server) SUITE_DHCP_SERVER=$2; shift 2 ;;
    --subnet) SUITE_SUBNET=$2; shift 2 ;;
    --smb-name) SUITE_SMB_NAME=$2; shift 2 ;;
    --http-port) SUITE_HTTP_PORT=$2; shift 2 ;;
    --ftp-port) SUITE_FTP_PORT=$2; shift 2 ;;
    --nettest-port) SUITE_NETTEST_PORT=$2; shift 2 ;;
    --agent) SUITE_AGENT=$2; shift 2 ;;
    --no-services) SUITE_NO_SERVICES=1; shift ;;
    --no-smb) SUITE_NO_SMB=1; shift ;;
    --net) NET=$2; shift 2 ;;
    --steps) STEPS=$2; shift 2 ;;
    --size) SIZE=$2; shift 2 ;;
    --ping-count) PINGS=$2; shift 2 ;;
    --rtt-count) RTTS=$2; shift 2 ;;
    --soak) SOAK=$2; shift 2; case ",$STEPS," in *,soak,*) ;; *) STEPS="$STEPS,soak" ;; esac ;;
    --out) RES=$2; shift 2 ;;
    *) sed -n '2,/^\. /p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//'; exit 2 ;;
  esac
done
NET=${NET:-${SUITE_NET:-dut}}
case $NET in
  dut) SVC=$SVC_GUEST GW=10.0.3.2 MAC=$DUT_MAC SMBNAME=E1KHOST ;;
  ctl) SVC=10.0.2.4 GW=10.0.2.2 MAC=52:54:00:12:34:56 SMBNAME=E1KCTL ;;
  lan) SVC= GW= MAC= SMBNAME=E1KHOST
       for v in SUITE_SERVICES SUITE_TARGET SUITE_MAC; do
         eval "[ -n \"\${$v:-}\" ]" || { echo "netsuite.sh: --net lan needs $v (--services, --target, --mac or --config)" >&2; exit 2; }
       done ;;
  *) echo "netsuite.sh: --net dut, ctl or lan" >&2; exit 2 ;;
esac
SVC=${SUITE_SERVICES:-$SVC} GW=${SUITE_TARGET:-$GW} MAC=${SUITE_MAC:-$MAC} SMBNAME=${SUITE_SMB_NAME:-$SMBNAME}
DHCPSRV=${SUITE_DHCP_SERVER:-$GW} SUBNET=${SUITE_SUBNET:-${GW%.*}.}
HTTPP=${SUITE_HTTP_PORT:-80} FTPP=${SUITE_FTP_PORT:-21} NTP=${SUITE_NETTEST_PORT:-$NETTEST_PORT}
HP=; [ "$HTTPP" = 80 ] || HP=:$HTTPP
if [ -n "${SUITE_AGENT:-}" ]; then
  VM_AGENT_HOST=${SUITE_AGENT%%:*}; export VM_AGENT_HOST
  case $SUITE_AGENT in *:*) VM_AGENT_PORT=${SUITE_AGENT#*:}; export VM_AGENT_PORT ;; esac
fi
# remote.sh follows $RCAGENT_HOST only without VM_AGENT_HOST: pin it to this run's agent
VM_AGENT_HOST=${VM_AGENT_HOST:-$AGENT_HOST}; export VM_AGENT_HOST
RES=${RES:-$OUT/suite/$(date +%Y%m%d-%H%M%S)-$NET}
mkdir -p "$RES"
SUM=$RES/summary.txt
G='C:\SUITE'
NT="$G\\NETTEST.EXE"
EXE=$REPO/build/tools/NETTEST.EXE
fails=0

note() { echo "$*" | tee -a "$SUM"; }
PREFIX=      # "soak-" while the soak runs the steps
BIND=        # "-b LEASE" for NETTEST (not "b": step_http's byte count is $b)
result() {  # result STEP OK(0/1) DETAILS...
  st=$1; ok=$2; shift 2
  if [ "$ok" = 0 ]; then r=ok; else r=fail; fails=$((fails + 1)); fi
  note "step=$PREFIX$st result=$r $*"
}
kv() { sed -n "s/.*[ ]$1=\([^ ]*\).*/\1/p" "$2" | tail -1 | tr -d '\r'; }
hostsum() { python3 -I -c 'import sys,zlib
c=0; n=0
with open(sys.argv[1], "rb") as f:
    while True:
        b = f.read(1 << 20)
        if not b: break
        c = zlib.crc32(b, c); n += len(b)
print("bytes=%d crc32=%08X" % (n, c))' "$1" 2> /dev/null || echo "bytes=0 crc32=none"; }
# grun SECS LOG CMD: run CMD in the guest through COMMAND.COM, its stdout to LOG
grun() { t=$1 log=$2; shift 2; printf '> %s\n' "$*" >> "$log"; "$R" run --capture --wait --timeout "$t" "$*" >> "$log" 2>&1; }
# crlf FILE: the guest wants CR LF
crlf() { sed -i 's/\r*$/\r/' "$1"; }

# ---- preparation ----
"$R" ping > "$RES/agent.txt" 2>&1 || { echo "netsuite.sh: RCAGENT does not answer (cycle.sh first)" >&2; exit 1; }
[ -f "$EXE" ] || { echo "netsuite.sh: no $EXE (make tools)" >&2; exit 1; }
export SVC_NET=$NET
SVCNET=$NET
if [ "$NET" = lan ]; then VM_SVC_BIND=${SUITE_SERVICES_BIND:-$SVC}; export VM_SVC_BIND; SVCNET=lan:$VM_SVC_BIND; fi
svc_paths    # SVC_BIND, SVC_ROOT (the served files) and SVC_DIR of this set (vm.conf)
if [ "${SUITE_NO_SERVICES:-0}" = 1 ]; then
  [ -f "$SVC_ROOT/testdata/TESTDATA.SUM" ] || { echo "netsuite.sh: --no-services needs $SVC_ROOT/testdata/TESTDATA.SUM, the served file's sum" >&2; exit 1; }
  echo "netsuite.sh: services left alone (--no-services)" > "$RES/services.txt"
else
[ "$(cat "$SVC_DIR/net" 2> /dev/null)" = "$SVCNET" ] || sh "$D/services.sh" stop > /dev/null
if ! sh "$D/services.sh" status > "$RES/services.txt" 2>&1 || ! grep -q "bytes=$((SIZE * 1048576)) " "$SVC_ROOT/testdata/TESTDATA.SUM" 2> /dev/null; then
  sh "$D/services.sh" start --size "$SIZE" >> "$RES/services.txt" 2>&1
  sh "$D/services.sh" status >> "$RES/services.txt" 2>&1 || { cat "$RES/services.txt"; echo "netsuite.sh: services not up" >&2; exit 1; }
fi
fi
WANT=$(cat "$SVC_ROOT/testdata/TESTDATA.SUM")
WANT_CRC=$(echo "$WANT" | sed -n 's/.*crc32=\([0-9A-F]*\).*/\1/p')
WANT_BYTES=$((SIZE * 1048576))
"$R" mkdir "$G" > /dev/null 2>&1
"$R" rm -r "$G" > /dev/null 2>&1; "$R" mkdir "$G" > /dev/null
"$R" put "$EXE" "$NT" > /dev/null || { echo "netsuite.sh: could not put NETTEST.EXE" >&2; exit 1; }
{
  echo "suite start=$(date -Iseconds) net=$NET services=$SVC gateway=$GW mac=$MAC size_mib=$SIZE"
  [ "$NET" = lan ] && echo "lan dhcp_server=$DHCPSRV subnet=$SUBNET http_port=$HTTPP ftp_port=$FTPP nettest_port=$NTP smb_name=$SMBNAME agent=${VM_AGENT_HOST:-127.0.0.1}:${VM_AGENT_PORT:-$AGENT_PORT}"
  # the installed driver
  drv=$("$R" ls 'C:\WINDOWS\SYSTEM\W98E1KE.SYS' 2> /dev/null | tr '\t' ' ' | tr -d '\r')
  echo "build label=$(cat "$REPO/build/win98/build-label.txt" 2> /dev/null) driver=$drv"
  echo "host_file $WANT"
} | tee -a "$SUM"
LOCAL=

# ---- steps ----
step_dhcp() {
  l=$RES/dhcp.txt
  "$R" run --wait --timeout 60 'C:\WINDOWS\WINIPCFG.EXE /ALL /BATCH C:\SUITE\IPCFG.TXT' > "$l" 2>&1
  "$R" get "$G\\IPCFG.TXT" "$RES/ipcfg.txt" >> "$l" 2>&1
  # the block of the adapter with our MAC
  m=$(echo "$MAC" | tr ':a-f' '-A-F')
  awk -v m="$m" 'BEGIN{RS="\r?\n\r?\n"} index(toupper($0), m)' "$RES/ipcfg.txt" | tr -d '\r' > "$RES/ipcfg-card.txt"
  ip=$(sed -n 's/.*IP Address[ .]*: *\([0-9.]*\).*/\1/p' "$RES/ipcfg-card.txt" | head -1)
  srv=$(sed -n 's/.*DHCP Server[ .]*: *\([0-9.]*\).*/\1/p' "$RES/ipcfg-card.txt" | head -1)
  dhcp=$(sed -n 's/.*DHCP Enabled[ .]*: *\([A-Za-z]*\).*/\1/p' "$RES/ipcfg-card.txt" | head -1)
  ok=1
  case $ip in "$SUBNET"*) { [ "$DHCPSRV" = any ] || [ "$srv" = "$DHCPSRV" ]; } && [ "$dhcp" = Yes ] && ok=0 ;; esac
  [ $ok = 0 ] && LOCAL=$ip
  result dhcp $ok "ip=${ip:-none} dhcp_server=${srv:-none} dhcp_enabled=${dhcp:-?}"
}

step_ping() {
  l=$RES/ping.txt
  grun $((PINGS * 3 + 60)) "$l" "PING -n $PINGS -w 1000 $GW"
  tr -d '\r' < "$l" > "$l.u" && mv "$l.u" "$l"
  sent=$(sed -n 's/.*Sent = \([0-9]*\).*/\1/p' "$l" | tail -1)
  recv=$(sed -n 's/.*Received = \([0-9]*\).*/\1/p' "$l" | tail -1)
  lost=$(sed -n 's/.*Lost = \([0-9]*\).*/\1/p' "$l" | tail -1)
  rtt=$(grep -i 'Minimum' "$l" | tail -1 | tr -d ' ' | tr ',' ' ')
  [ "$sent" = "$PINGS" ] && [ "$lost" = 0 ]; result ping $? "target=$GW sent=${sent:-0} received=${recv:-0} lost=${lost:-?} $rtt"
}

step_http() {
  l=$RES/http.txt
  grun 1800 "$l" "$NT -h $SVC -p $HTTPP ${LOCAL:+-b $LOCAL} get /TESTDATA.BIN"
  c=$(kv crc32 "$l"); b=$(kv bytes "$l")
  [ "$(kv result "$l")" = ok ] && [ "$c" = "$WANT_CRC" ] && [ "$b" = "$WANT_BYTES" ]
  result http $? "bytes=${b:-0} crc32=${c:-none} want=$WANT_CRC mbit=$(kv mbit "$l")"
}

step_ftp() {
  l=$RES/ftp.txt
  tag=${1:-FTP}
  rm -f "$SVC_ROOT/ftp/UP/$tag.BIN"
  # FTP.EXE takes no port on its command line: another port than 21 goes
  # through the script's own "open"
  if [ "$FTPP" = 21 ]; then open= host=" $SVC"; else open="open $SVC $FTPP\n" host=; fi
  printf "${open}user suite suite\\nbinary\\nget TESTDATA.BIN C:\\\\SUITE\\\\%s.BIN\\nput C:\\\\SUITE\\\\%s.BIN UP/%s.BIN\\nbye\\n" "$tag" "$tag" "$tag" > "$RES/ftp.scr"
  crlf "$RES/ftp.scr"
  "$R" put "$RES/ftp.scr" "$G\\FTP.SCR" > /dev/null 2>&1
  grun 3600 "$l" "FTP -n -s:$G\\FTP.SCR$host"
  grun 600 "$l" "$NT sum $G\\$tag.BIN"
  gc=$(kv crc32 "$l"); gb=$(kv bytes "$l")
  up=$(hostsum "$SVC_ROOT/ftp/UP/$tag.BIN"); uc=${up#*crc32=}; ub=$(echo "$up" | sed 's/bytes=\([0-9]*\).*/\1/')
  rates=$(tr -d '\r' < "$l" | sed -n 's/^ftp: \([0-9]*\) bytes \([a-z]*\) in \([0-9.]*\)Seconds \([0-9.]*\)Kbytes\/sec.*/\2=\4KB\/s/p' | tail -2 | tr '\n' ' ')
  "$R" rm "$G\\$tag.BIN" > /dev/null 2>&1
  [ "$gc" = "$WANT_CRC" ] && [ "$gb" = "$WANT_BYTES" ] && [ "$uc" = "$WANT_CRC" ] && [ "$ub" = "$WANT_BYTES" ]
  result ftp $? "get_crc32=${gc:-none} put_crc32=${uc:-none} want=$WANT_CRC $rates"
}

step_smb() {
  l=$RES/smb.txt
  tag=${1:-SMB}
  rm -f "$SVC_ROOT/share/UP/$tag.BIN"
  grun 120 "$l" "NET USE Z: /DELETE /YES"
  printf '10.0.3.4\tE1KHOST\t#PRE\r\n10.0.2.4\tE1KCTL\t#PRE\r\n' > "$RES/lmhosts"
  [ "$NET" = lan ] && printf '%s\t%s\t#PRE\r\n' "$SVC" "$SMBNAME" > "$RES/lmhosts"
  "$R" put "$RES/lmhosts" 'C:\WINDOWS\LMHOSTS' > /dev/null  2>&1
  grun 60 "$l" "NBTSTAT -R"
  grun 120 "$l" "NET USE Z: \\\\$SMBNAME\\SUITE /YES"
  t0=$(date +%s)
  grun 3600 "$l" "COPY /B Z:\\TESTDATA.BIN $G\\$tag.BIN"
  t1=$(date +%s)
  grun 3600 "$l" "COPY /B $G\\$tag.BIN Z:\\UP\\$tag.BIN"
  t2=$(date +%s)
  grun 120 "$l" "NET USE Z: /DELETE /YES"
  grun 600 "$l" "$NT sum $G\\$tag.BIN"
  gc=$(kv crc32 "$l"); gb=$(kv bytes "$l")
  up=$(hostsum "$SVC_ROOT/share/UP/$tag.BIN"); uc=${up#*crc32=}; ub=$(echo "$up" | sed 's/bytes=\([0-9]*\).*/\1/')
  "$R" rm "$G\\$tag.BIN" > /dev/null 2>&1
  [ "$gc" = "$WANT_CRC" ] && [ "$gb" = "$WANT_BYTES" ] && [ "$uc" = "$WANT_CRC" ] && [ "$ub" = "$WANT_BYTES" ]
  result smb $? "get_crc32=${gc:-none} put_crc32=${uc:-none} want=$WANT_CRC get_s=$((t1 - t0)) put_s=$((t2 - t1))"
}

step_nettest() {
  l=$RES/nettest.txt
  BIND=${LOCAL:+-b $LOCAL}
  grun 1800 "$l" "$NT -h $GW -p $NTP $BIND -n $WANT_BYTES up"
  u=$(kv mbit "$l"); ur=$(kv result "$l")
  grun 1800 "$l" "$NT -h $GW -p $NTP $BIND -n $WANT_BYTES down"
  d=$(kv mbit "$l"); dr=$(kv result "$l")
  grun $((RTTS * 2 + 60)) "$l" "$NT -h $GW -p $NTP $BIND -n $RTTS rtt"
  rr=$(kv result "$l")
  [ "$ur" = ok ] && [ "$dr" = ok ] && [ "$rr" = ok ]
  result nettest $? "up_mbit=${u:-0} down_mbit=${d:-0} rtt_lost=$(kv lost "$l") min_us=$(kv min_us "$l") median_us=$(kv median_us "$l") p99_us=$(kv p99_us "$l") max_us=$(kv max_us "$l")"
}

step_ie() {
  l=$RES/ie.txt
  # without this the first start of Internet Explorer opens the Internet Connection Wizard
  printf 'REGEDIT4\r\n\r\n[HKEY_CURRENT_USER\\Software\\Microsoft\\Internet Connection Wizard]\r\n"Completed"=hex:01,00,00,00\r\n\r\n' > "$RES/icw.reg"
  "$R" put "$RES/icw.reg" "$G\\ICW.REG" > /dev/null 2>&1
  "$R" run --wait --timeout 30 "C:\\WINDOWS\\REGEDIT.EXE /s $G\\ICW.REG" > "$l" 2>&1
  "$R" run 'C:\PROGRA~1\INTERN~1\IEXPLORE.EXE http://'"$SVC$HP"'/' >> "$l" 2>&1
  pid=$(sed -n 's/^pid \(0x[0-9A-Fa-f]*\)$/\1/p' "$l" | tail -1)
  sleep 20
  # after a long run Windows has turned the display off (the screen is black
  # text mode); a Shift through the monitor's keyboard turns it on again
  [ "$NET" = lan ] || python3 "$D/vmctl.py" --sock "$MON" keys shift >> "$l" 2>&1
  sleep 3
  "$R" shot "$RES/ie.png" >> "$l" 2>&1
  "$R" windows >> "$l" 2>&1
  [ -n "$pid" ] && "$R" kill "$pid" >> "$l" 2>&1
  grep -q 'W98E1KE network suite' "$l"
  note "step=ie result=review screenshot=ie.png title_seen=$([ $? = 0 ] && echo yes || echo no)"
}

step_soak() {
  [ "$SOAK" -gt 0 ] || { result soak 1 "needs --soak MINUTES"; return; }
  # sl, not l: every step_* sets l to its own log (sh has no local variables)
  sl=$RES/soak.txt
  end=$(( $(date +%s) + SOAK * 60 ))
  pings=$((SOAK * 60))
  BIND=${LOCAL:+-b $LOCAL}
  "$R" rm "$G\\SOAKPING.TXT" "$G\\SOAKRTT.TXT" > /dev/null 2>&1
  "$R" run --hidden --shell "PING -n $pings -w 1000 $GW > $G\\SOAKPING.TXT" >> "$sl" 2>&1
  "$R" run --hidden "$NT -h $GW -p $NTP $BIND -n $((SOAK * 600)) -i 100 -o $G\\SOAKRTT.TXT rtt" >> "$sl" 2>&1
  round=0 bad=0
  while [ "$(date +%s)" -lt "$end" ]; do
    round=$((round + 1))
    # the marker in the soak's log and in each step's, which the rounds append to
    for f in soak http ftp smb nettest; do echo "== round $round $(date -Iseconds)" >> "$RES/$f.txt"; done
    before=$fails
    PREFIX=soak-; step_http; step_ftp SOAKF; [ "${SUITE_NO_SMB:-0}" = 1 ] || step_smb SOAKS
    for dir in down up; do
      grun 1800 "$RES/nettest.txt" "$NT -h $GW -p $NTP $BIND -n $((WANT_BYTES / 2)) $dir"
      [ "$(kv result "$RES/nettest.txt")" = ok ]
      result "nettest-$dir" $? "bytes=$((WANT_BYTES / 2)) mbit=$(kv mbit "$RES/nettest.txt")"
    done
    PREFIX=
    bad=$((bad + fails - before)); fails=$before
  done
  # the background ping and rtt end on their own about now
  i=0
  while [ $i -lt 120 ] && ! { "$R" get "$G\\SOAKPING.TXT" "$RES/soakping.txt" > /dev/null 2>&1 && grep -q 'Lost =' "$RES/soakping.txt" &&
        "$R" get "$G\\SOAKRTT.TXT" "$RES/soakrtt.txt" > /dev/null 2>&1 && grep -q '^done' "$RES/soakrtt.txt"; }; do
    sleep 10; i=$((i + 1))
  done
  lost=$(tr -d '\r' < "$RES/soakping.txt" 2> /dev/null | sed -n 's/.*Lost = \([0-9]*\).*/\1/p' | tail -1)
  rr=$(kv result "$RES/soakrtt.txt")
  [ "$bad" = 0 ] && [ "$lost" = 0 ] && [ "$rr" = ok ]
  result soak $? "minutes=$SOAK rounds=$round failed_transfers=$bad ping_lost=${lost:-?} rtt_lost=$(kv lost "$RES/soakrtt.txt") rtt_late=$(kv late "$RES/soakrtt.txt") rtt_median_us=$(kv median_us "$RES/soakrtt.txt") rtt_p99_us=$(kv p99_us "$RES/soakrtt.txt") rtt_max_us=$(kv max_us "$RES/soakrtt.txt")"
}

for s in $(echo "$STEPS" | tr ',' ' '); do
  case $s in
    dhcp|ping|http|ftp|smb|nettest|ie|soak) echo "netsuite.sh: $s ..." >&2; "step_$s" ;;
    *) echo "netsuite.sh: unknown step $s" >&2; fails=$((fails + 1)) ;;
  esac
done
if [ "$NET" = lan ]; then
  # no port 0xE9 on a PC: the driver's ring through E1KLOG.EXE (tools/README.md)
  { "$R" put "$REPO/build/tools/E1KLOG.EXE" "$G\\E1KLOG.EXE" &&
    "$R" run --wait --timeout 60 "$G\\E1KLOG.EXE /o $G\\E1K.LOG" &&
    "$R" get "$G\\E1K.LOG" "$RES/e1k.log"; } > "$RES/e1klog.txt" 2>&1
  "$R" rm "$G\\E1KLOG.EXE" "$G\\E1K.LOG" > /dev/null 2>&1
else
  cp "$DEBUGCON" "$RES/debugcon.log" 2> /dev/null
fi
"$R" rm "$G\\NETTEST.EXE" "$G\\FTP.SCR" "$G\\IPCFG.TXT" > /dev/null 2>&1
[ $fails = 0 ] && r=ok || r=fail
note "suite result=$r failed_steps=$fails end=$(date -Iseconds) results=$RES"
[ $fails = 0 ]
