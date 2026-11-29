#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# package_release.sh LABEL - the release's packages into dist/, after
# tools/build_all.sh (docs/build.md "Releases"):
#
#   dist/w98e1ke-LABEL.zip    the kit (make kit with E1K_BUILD set the same way)
#
# LABEL is the version of include/version.h plus $E1K_BUILD (empty for a
# numbered release, "-dev.<UTC time>.g<commit>" for a development build).
# The source archive is tools/source_archive.sh's (it needs git). Earlier
# packages and SHA256SUMS in dist/ are removed first.
set -eu
cd "$(dirname "$0")/.."
LABEL=${1:?usage: package_release.sh LABEL}
VER=$(sed -n 's/^#define E1K_VERSION_STR *"\([^"]*\)".*/\1/p' include/version.h)
[ "$LABEL" = "$VER${E1K_BUILD:-}" ] || {
  echo "package_release.sh: label $LABEL is not version.h's $VER plus E1K_BUILD (${E1K_BUILD:-empty})" >&2; exit 1; }
KIT=build/w98e1ke-$LABEL.zip
[ -f "$KIT" ] || { echo "package_release.sh: no $KIT (tools/build_all.sh with the same E1K_BUILD)" >&2; exit 1; }
mkdir -p dist
rm -f dist/w98e1ke-* dist/SHA256SUMS
cp "$KIT" dist/
ls -l dist
