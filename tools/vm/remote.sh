#!/bin/sh
# SPDX-License-Identifier: MIT
# remote.sh VERB ARGS... - RCAGENT's client (rcremote.py from $RCAGENT_DIR,
# https://github.com/oblakhh/RCAGENT)
# aimed at this VM's agent: 127.0.0.1:$AGENT_PORT, token from
# $RCAGENT_KEY_FILE. VM_AGENT_HOST (and VM_AGENT_PORT) aim it elsewhere.
# Without VM_AGENT_HOST, RCAGENT_HOST does that too, with RCAGENT_PORT
# (default 9898), as for rcremote.py itself. Verbs:
# `tools/vm/remote.sh --help`, or the RCAGENT repository's docs/usage.md.
# Examples:
#   tools/vm/remote.sh ping
#   tools/vm/remote.sh get 'C:\BOOTLOG.TXT' tmp/vm/bootlog.txt
#   tools/vm/remote.sh run --wait --timeout 60 'C:\WINDOWS\REGEDIT.EXE /s C:\X.REG'
#   RCAGENT_HOST=PCIP tools/vm/remote.sh ping
. "$(dirname "$0")/vm.conf"
export RCAGENT_KEY_FILE
if [ -z "${VM_AGENT_HOST:-}" ] && [ -n "${RCAGENT_HOST:-}" ]; then
  exec python3 "$RCREMOTE_PY" "$@"
fi
exec $RCREMOTE "$@"
