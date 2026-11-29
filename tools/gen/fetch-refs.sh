#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# fetch-refs.sh - fetch the reference sources into ref/ (gitignored) at
# pinned commits: Linux e1000e (GPL-2.0, read for behaviour only, never
# copied), Intel's BSD-3 shared code as FreeBSD carries it (the source of
# ported code), and QEMU's e1000e model. Shallow, blob-filtered, sparse
# clones of the GitHub mirrors. Idempotent: a reference already at its pin is left alone; one
# at another commit is moved to the pin. Every checkout is verified
# against the pinned commit. The pins are listed in docs/hw/README.md and
# ref/README.md; change all three together.
#
# Usage: tools/gen/fetch-refs.sh [linux|freebsd|qemu ...]   (default: all)
set -eu
cd "$(dirname "$0")/../.."

# name|repository|tag|commit the tag points to|a file that must exist|
# sparse-checkout patterns (gitignore syntax, non-cone mode)
PINS='
linux|https://github.com/torvalds/linux.git|v7.3|c03c1a14507dfaf8b856c2608f9ac216021fc222|drivers/net/ethernet/intel/e1000e/ich8lan.c|/drivers/net/ethernet/intel/e1000e/
freebsd|https://github.com/freebsd/freebsd-src.git|release/15.1.0|96841ea08dcfa84b954a32dc5ae1a26c28966cf4|sys/dev/e1000/e1000_ich8lan.c|/sys/dev/e1000/
qemu|https://github.com/qemu/qemu.git|v11.1.3|005c61c0ef6f6ae615283440b4bb7be51b2c6ddd|hw/net/e1000e_core.c|/hw/net/e1000e* /hw/net/e1000x* /hw/net/e1000_regs.h
'

die() { echo "fetch-refs: $*" >&2; exit 1; }

# fetch_one name url tag commit must patterns...
fetch_one() {
    name=$1 url=$2 tag=$3 commit=$4 must=$5
    shift 5
    dir=ref/$name
    if [ -d "$dir/.git" ]; then
        have=$(git -C "$dir" rev-parse -q --verify 'HEAD^{commit}' || true)
        if [ "$have" = "$commit" ]; then
            git -C "$dir" sparse-checkout set --no-cone "$@"
            [ -f "$dir/$must" ] || die "$name: $must missing at $commit"
            echo "fetch-refs: $name at $tag ($commit), up to date"
            return 0
        fi
    else
        mkdir -p "$dir"
        git -C "$dir" init -q
        git -C "$dir" remote add origin "$url"
    fi
    git -C "$dir" config remote.origin.url "$url"
    git -C "$dir" config remote.origin.promisor true
    git -C "$dir" config remote.origin.partialclonefilter blob:none
    git -C "$dir" sparse-checkout set --no-cone "$@"
    echo "fetch-refs: $name: fetching $tag from $url"
    git -C "$dir" fetch -q --depth 1 --filter=blob:none --no-tags origin \
        "+refs/tags/$tag:refs/tags/$tag"
    got=$(git -C "$dir" rev-parse "refs/tags/$tag^{commit}")
    [ "$got" = "$commit" ] ||
        die "$name: tag $tag is $got upstream, pinned $commit"
    git -C "$dir" -c advice.detachedHead=false checkout -q --detach "$commit"
    have=$(git -C "$dir" rev-parse 'HEAD^{commit}')
    [ "$have" = "$commit" ] || die "$name: checkout is $have, not $commit"
    [ -f "$dir/$must" ] || die "$name: $must missing at $commit"
    echo "fetch-refs: $name at $tag ($commit)"
}

want=${*:-linux freebsd qemu}
for w in $want; do
    line=$(printf '%s\n' "$PINS" | grep "^$w|") || die "unknown reference: $w"
    old_ifs=$IFS
    IFS='|'
    # shellcheck disable=SC2086
    set -- $line
    IFS=$old_ifs
    name=$1 url=$2 tag=$3 commit=$4 must=$5 patterns=$6
    # shellcheck disable=SC2086
    fetch_one "$name" "$url" "$tag" "$commit" "$must" $patterns
done
