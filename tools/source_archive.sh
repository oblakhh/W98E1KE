#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# source_archive.sh LABEL - dist/w98e1ke-LABEL-source.tar.gz: the committed
# tree of HEAD (git archive), the folder w98e1ke-LABEL/ inside. The release
# workflow publishes it next to the kit (docs/build.md "Releases").
set -eu
cd "$(dirname "$0")/.."
LABEL=${1:?usage: source_archive.sh LABEL}
mkdir -p dist
git archive --format=tar.gz --prefix="w98e1ke-$LABEL/" -o "dist/w98e1ke-$LABEL-source.tar.gz" HEAD
ls -l "dist/w98e1ke-$LABEL-source.tar.gz"
