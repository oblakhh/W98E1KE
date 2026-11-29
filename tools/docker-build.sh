#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# docker-build.sh [COMMAND...] - the build in the container of docker/Dockerfile
# on your own machine (docker/README.md), with the checkout mounted at /work
# and your uid (and the checkout's group: under sg docker your current group
# would be docker), so everything lands in build/ of this checkout and is yours.
#
#   tools/docker-build.sh                 # tools/build_all.sh: make, make test, make kit
#   tools/docker-build.sh make clean      # any other command in the container
#
# Uses docker, or podman when docker is missing ($DOCKER overrides). The image
# is built (or brought up to date) first: $IMAGE, default w98e1ke-build.
# $E1K_BUILD (a development label, docs/build.md "The version") is passed
# through. CI builds the same image with docker/build-push-action
# (.github/workflows/ci.yaml).
#
# When your account is in the group docker but this session was started
# before it was added, run it as: sg docker -c tools/docker-build.sh
set -eu
cd "$(dirname "$0")/.."
DOCKER=${DOCKER:-$(command -v docker || command -v podman || true)}
[ -n "$DOCKER" ] || { echo "docker-build.sh: neither docker nor podman found" >&2; exit 2; }
IMAGE=${IMAGE:-w98e1ke-build}
"$DOCKER" build -t "$IMAGE" -f docker/Dockerfile docker/
USERNS=
case "$(basename "$DOCKER")" in podman*) USERNS=--userns=keep-id ;; esac
[ $# -gt 0 ] || set -- tools/build_all.sh
# shellcheck disable=SC2086
exec "$DOCKER" run --rm $USERNS -u "$(id -u):$(stat -c %g .)" -e HOME=/tmp -e E1K_BUILD \
    -v "$PWD:/work" -w /work "$IMAGE" "$@"
