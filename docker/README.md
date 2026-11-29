# docker/

The build container of W98E1KE: one image with every tool `make`,
`make test` and `make kit` need, so the project builds the same way on
any x86-64 machine with Docker or Podman and in CI. It is for
developers. Building natively is described in
[docs/build.md](../docs/build.md), the toolchain itself in
[docs/toolchain.md](../docs/toolchain.md).

| File | What |
| --- | --- |
| `Dockerfile` | the image: Debian trixie (slim) pinned by digest, with make, gcc, libc6-dev, python3, MinGW-w64 for i686 (win32 variant, with binutils and the MinGW headers and import libraries), zip, git |

The repository is not copied into the image. The checkout is mounted at
`/work`, the working directory. The image downloads nothing but Debian
packages, and the base is pinned:

| What | Pin |
| --- | --- |
| base image | `debian:trixie-20261104-slim@sha256:a72b4433de1cf7d6bae0c4cee74d0547f58601a643b3375f070c51600d63b6b2` |

The packages are those of the Debian release at the time the image is
built. To move to a newer base, change the tag and the digest together.
The Dockerfile stops if `i686-w64-mingw32-gcc` is not the win32 thread
variant or `windres` is missing. The image has no Open Watcom, so `make
tools` in it leaves out `E1KPM.EXE` and `DPMIMAP.EXE`, which the kit does
not carry ([docs/build.md](../docs/build.md) "`make tools` and `make tools-test`").

## Use

On your machine, as yourself (the output in `build/` belongs to you):

    tools/docker-build.sh                 # builds the image, then tools/build_all.sh
    tools/docker-build.sh make clean      # any other command
    make docker                           # the same as the first line

When your account was added to the group `docker` after your session
started, run it as `sg docker -c tools/docker-build.sh`.

By hand, as CI does it:

    docker build -t w98e1ke-build -f docker/Dockerfile docker/
    docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$PWD:/work" w98e1ke-build tools/build_all.sh

The container runs as the calling user, not as root, so everything the
build writes into the checkout (`build/`, `dist/`) belongs to that user.
`HOME=/tmp` gives tools a writable home, since the user ID has no entry
in the image. Nothing else in the checkout is written (the Python
checkers write no `__pycache__`).

CI (`.github/workflows/ci.yaml`) and the release workflow
(`release.yaml`) build this image with `docker/build-push-action` and the
GitHub Actions cache, tagged `w98e1ke-build:ci`
([docs/build.md](../docs/build.md) "Continuous integration",
"Releases").
