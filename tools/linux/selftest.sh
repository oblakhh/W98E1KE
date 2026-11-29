#!/bin/sh
# SPDX-License-Identifier: MIT
# selftest.sh - the host side of the test tools against each other, on
# 127.0.0.1, without the VM (`make tools-test`, tools/README.md):
# tools/vm/services.sh start with a 4 MiB test file in a scratch $VM_OUT on
# ports 23000 + n (VM_SVC_BASE, so a running set on 13000 + n is not
# touched), svcprobe.py against each service, nettest.py's client modes
# against its server, then services.sh stop. Exit 0 when all pass.
set -u
R=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/e1k-selftest.XXXXXX")
export VM_OUT=$T VM_DIR=$T VM_SVC_BASE=${VM_SVC_BASE:-23000}
trap 'sh "$R/tools/vm/services.sh" stop > /dev/null; rm -rf "$T"' EXIT
fail=0
sh "$R/tools/vm/services.sh" start --size 4 || exit 1
sh "$R/tools/vm/services.sh" status || fail=1
P=$((VM_SVC_BASE + 101))
for m in up down; do
  python3 -I "$R/tools/linux/nettest.py" $m --port $P --bytes 20000000 | grep -q 'result=ok' || { echo "selftest: nettest $m failed"; fail=1; }
done
python3 -I "$R/tools/linux/nettest.py" rtt --port $P --count 200 | tee /dev/stderr | grep -q 'result=ok' || fail=1
# the HTTP file is the data file
python3 -I -c 'import sys,urllib.request,zlib
b = urllib.request.urlopen("http://127.0.0.1:%s/TESTDATA.BIN" % sys.argv[1]).read()
want = open(sys.argv[2]).read().split()[1]
got = "crc32=%08X" % zlib.crc32(b)
print("selftest: http TESTDATA.BIN %d bytes %s (%s)" % (len(b), got, "ok" if got == want else "MISMATCH"))
sys.exit(got != want)' $((VM_SVC_BASE + 80)) "$T/testdata/TESTDATA.SUM" || fail=1
[ $fail = 0 ] && echo "selftest: all ok" || echo "selftest: FAILED"
exit $fail
