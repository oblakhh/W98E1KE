#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# release_notes.sh VERSION - the section "## W98E1KE VERSION" of
# RELEASE-NOTES.md on stdout, without its heading, up to the next "## "
# heading. The release workflow takes the release's text from it
# (docs/build.md "Releases"). Exits 1 when there is no such section or it is
# empty. A heading that still says "unreleased" gets a warning on stderr.
set -eu
cd "$(dirname "$0")/.."
VERSION=${1:?usage: release_notes.sh VERSION}
H="## W98E1KE $VERSION"
# the heading is H alone or H followed by a space ("## W98E1KE 0.5.0 (date)"),
# so 0.5.0 does not match 0.5.01
match='index($0, h) == 1 && (length($0) == length(h) || substr($0, length(h) + 1, 1) == " ")'
heading=$(awk -v h="$H" "/^## / && $match { print; exit }" RELEASE-NOTES.md)
[ -n "$heading" ] || { echo "release_notes.sh: RELEASE-NOTES.md has no section '$H'" >&2; exit 1; }
case "$heading" in
  *[Uu]nreleased*) echo "release_notes.sh: the heading still says unreleased: $heading" >&2 ;;
esac
notes=$(awk -v h="$H" "/^## / { p = ($match); next } p" RELEASE-NOTES.md | sed "/./,\$!d")
printf '%s\n' "$notes" | grep -q . || { echo "release_notes.sh: the section '$H' is empty" >&2; exit 1; }
printf '%s\n' "$notes"
