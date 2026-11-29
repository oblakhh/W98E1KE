#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# build_all.sh - the whole build: make, make test, make kit (docs/build.md).
# Runs natively and in the build container (docker/README.md), which CI
# starts as the runner's user with the checkout mounted at /work.
set -eu
cd "$(dirname "$0")/.."
make
make test
make kit
