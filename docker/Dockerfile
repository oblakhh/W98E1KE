# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# The build environment of W98E1KE (docker/README.md): make, gcc and
# libc6-dev (the host tests), python3 (the checkers), MinGW-w64 for i686 in
# its win32 thread variant (i686-w64-mingw32-gcc, binutils with windres, the
# headers and libndis.a: W98E1KE.SYS), zip and git (make kit). Nothing of the
# repository is copied into the image: the checkout is mounted at /work.
#
#   docker build -t w98e1ke-build -f docker/Dockerfile docker/
#   docker run --rm -v "$PWD:/work" w98e1ke-build tools/build_all.sh
#
# The base image is pinned by its digest; the packages come from that Debian
# release's archive. To move to a newer base, change the tag and the digest
# together. Nothing else is downloaded.

FROM debian:trixie-20261104-slim@sha256:a72b4433de1cf7d6bae0c4cee74d0547f58601a643b3375f070c51600d63b6b2

# gcc-mingw-w64-i686-win32 alone (not the gcc-mingw-w64-i686 metapackage, which
# also brings the posix variant): i686-w64-mingw32-gcc is then the win32 one
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        make gcc libc6-dev python3 \
        gcc-mingw-w64-i686-win32 binutils-mingw-w64-i686 mingw-w64-i686-dev \
        zip git \
 && rm -rf /var/lib/apt/lists/* \
 && i686-w64-mingw32-gcc -v 2>&1 | grep -q '^Thread model: win32$' \
 && command -v i686-w64-mingw32-windres >/dev/null

WORKDIR /work
