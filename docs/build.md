# Building W98E1KE

How to build W98E1KE from source on a Linux host: what each make target needs
and produces, where the version is kept, the build container, and how CI
and releases build the project. The toolchain facts behind the compiler
and linker flags are in [toolchain.md](toolchain.md), the set-up of a
machine in [development.md](development.md), the tests in the VM and on
a real PC in [testing.md](testing.md).

Contents: Requirements, `make`, `make test`, `make tools`, `make kit`, The version,
The build container, Continuous integration, Releases, `make clean`.

## Requirements

| What | For | Where it comes from |
| --- | --- | --- |
| GNU make, gcc, libc6-dev | everything, and the host tests of `core/` | the distribution |
| MinGW-w64 for i686, win32 variant (`i686-w64-mingw32-gcc`, its binutils with `windres`, the MinGW headers and `libndis.a`) | `W98E1KE.SYS` | the distribution (`gcc-mingw-w64-i686-win32`, `binutils-mingw-w64-i686`, `mingw-w64-i686-dev`) |
| python3 | the checkers in `tools/gen/` | the distribution |
| zip, git | `make kit` (the zip, its timestamps) | the distribution |

Docker or Podman replaces all of these: `make docker` (below). The
versions the project is built with are in [toolchain.md](toolchain.md).

## `make`

Builds the driver, `build/win98/W98E1KE.SYS`, from `ndis/` and `core/`
with MinGW-w64. The flags and why: [toolchain.md](toolchain.md).

## `make test`

Runs the host tests of `core/` (gcc, no Windows, no VM), the import
audit of `W98E1KE.SYS` against Windows 98 SE's `NDIS.SYS` exports
(`tools/gen/check_imports.py`), the cross-check of `ndis/ndis5.h`'s
constants, offsets and sizes against a repaired copy of MinGW's `ndis.h`
(`ndis/tests/xcheck.py`), the version check
(`make check-version`, below), and the tools' checks of the next
section. The tests in the VM and on a real PC
are separate ([testing.md](testing.md)).

## `make tools` and `make tools-test`

`make tools` builds the guest programs into `build/tools/` and audits
each against Windows 98 SE's DLL exports (`tools/gen/check_win32.py`,
lists in `tools/gen/exports/win98se/`): MinGW, no C runtime, subsystem
4.0.

| Program | Source | Imports |
| --- | --- | --- |
| `NETTEST.EXE` | `tools/win98/nettest/`, the network test program | `KERNEL32`, `WSOCK32` (Winsock 1.1) |
| `E1KLOG.EXE` | `tools/win98/e1klog/`, the driver's log (also in the kit) | `KERNEL32`, `ADVAPI32` |
| `DEVCYCL.EXE` | `tools/win98/devcycle/`, disable and enable without Device Manager | `KERNEL32`, `CFGMGR32` |
| `E1KWD.EXE` | `tools/win98/e1kwd/`, the revert without the network | `KERNEL32`, `USER32` |
| `PCISCAN.EXE`, `PEEK.EXE` | `tools/win98/pciscan/`, read-only PCI and memory diagnostics | `KERNEL32` and `ADVAPI32` for `PCISCAN.EXE`, `KERNEL32` for `PEEK.EXE` |

With Open Watcom in `$WATCOM` (default `/opt/watcom`), `make tools` also
builds `E1KPM.EXE` (16-bit DOS, `tools/dos/e1kpm/`, the post-mortem after
a hang) and `DPMIMAP.EXE` (Win16, `tools/win98/pciscan/dpmimap.c`, not
audited: an NE image). `make e1kpm` and `make dpmimap` build one alone.
The build container has no Open Watcom, so `make kit` there needs only
the MinGW programs.

`make tools-test` runs `make tools`, then the host-side self-test of the
test network's tools (`tools/linux/selftest.sh`: the services on
127.0.0.1 and ports 23000 + n, probed, nettest's client modes). `make
test` includes `tools-audit` (the MinGW programs and their audit),
`hwdump-test` (`tools/linux/hwdump.py selftest`) and `pmscan-test`
(`E1KPM`'s search on the host). The tools and how they are used:
[tools/README.md](../tools/README.md), [testing.md](testing.md).

## `make kit`

After `make` and `make tools`: `install/kit.sh` gathers the kit for users,
`build/kit/W98E1KE/`, and zips it to `build/w98e1ke-<label>.zip`.

| In the kit | From |
| --- | --- |
| `W98E1KE.SYS` | `build/win98/W98E1KE.SYS` |
| `W98E1KE.INF` | `install/W98E1KE.INF` |
| `RESERVE.REG`, `RESFREE.REG` | `install/RESERVE.REG`, `install/RESFREE.REG`: the memory reservation F0000000-F0000FFF and its undo ([windows98-ndis.md](windows98-ndis.md), "Resources") |
| `TCPWIN.REG`, `TCPDEF.REG` | `install/TCPWIN.REG`, `install/TCPDEF.REG`: Windows 98's TCP receive window (`DefaultRcvWindow` 64240) and its undo ([performance.md](performance.md), "TCP window") |
| `E1KLOG.EXE` | `build/tools/E1KLOG.EXE`, the log dump tool |
| `README.TXT` | `install/README.md` down to its `kit-end` marker, with the label in its version line |
| `RELNOTES.TXT` | `RELEASE-NOTES.md` |
| `LICENSE.TXT` | `LICENSE` |
| `NOTICE.TXT` | `NOTICE`, Intel's BSD notice for the ported code |

Names are 8.3 and upper case, text files get CR LF line ends. The
folder is named after the project, `W98E1KE`, but it is no install target:
the INF copies only `W98E1KE.SYS`, into `C:\WINDOWS\SYSTEM`, so the kit
and an installed driver never share a folder, wherever the user puts
the kit. (A later INF that installs into a folder of its own must not
call that folder `W98E1KE`.) The zip is reproducible:
sorted names, every file's time set to the commit's time (UTC), fixed
modes, no extra attributes (`zip -X`). `kit.sh` stops with a message
when the driver or the INF is missing.

## The version

`include/version.h` is the one place the version is kept:
`E1K_VERSION_MAJOR`, `_MINOR`, `_PATCH`, `E1K_VERSION_STR` ("0.5.0") and
`E1K_NAME_STR` ("W98E1KE"). The driver takes it from there at build
time, and `install/kit.sh` and the release workflow read `E1K_VERSION_STR`.

The label of a build is the version, followed by `$E1K_BUILD` when that
is set: empty for a release, `-dev.<UTC commit time
YYYYmmddHHMMSS>.g<short hash>` for a development build (the release
workflow sets it, and by hand it is `E1K_BUILD=-dev.test make kit`). The label
names the kit's zip and shows in `README.TXT`, and the driver gets it as
`E1K_BUILD_STR`. A change of `E1K_BUILD` relinks the driver
(`build/win98/build-label.txt` is its stamp), so a `make test` without
it after `E1K_BUILD=-dev.x make` leaves an unlabelled `W98E1KE.SYS`:
give the label again for the build that is deployed.

Copies that cannot include the header are checked by
`tools/gen/check_version.py` (`make check-version`, part of `make
test`): `version.h` is consistent with itself, `install/W98E1KE.INF`
names the name and the version in its first 5 lines, `README.md`,
`RELEASE-NOTES.md` and `install/README.md` name both in their first 12
lines, and `RELEASE-NOTES.md` has a `## W98E1KE <version>` heading. A
new version: change `version.h`, those lines, and add the release
notes' section, in one commit.

## The build container

`docker/Dockerfile` pins the toolchain's base (Debian trixie by digest),
and [docker/README.md](../docker/README.md) describes it. `make docker` (or
`tools/docker-build.sh`) builds the image `w98e1ke-build` and runs
`tools/build_all.sh` (`make`, `make test`, `make kit`) in it as the
calling user, with the checkout at `/work`, so `build/` stays the
caller's. `tools/docker-build.sh COMMAND...` runs any other command in
the container.

## Continuous integration

`.github/workflows/ci.yaml` runs on every push to any branch, a commit
that changes only documentation included, on pull requests and by hand.
It builds the image with `docker/build-push-action` (cached in the
GitHub Actions cache) and runs `tools/build_all.sh` in it as the
runner's user (`--user`, with `HOME=/tmp`): `make`, `make test` and
`make kit`, which builds `make tools` first. The build's files belong to
the runner's user, as in a native build. The kit's zip is kept
as the artifact `w98e1ke-kit`. A newer push to the same branch or pull
request cancels the run before it, except on `main`.

## Releases

`.github/workflows/release.yaml` runs on every new tag `v*` and by hand.
A push to a branch publishes nothing (CI builds it).

| Trigger | Label | Result |
| --- | --- | --- |
| a tag `vX.Y.Z` | `X.Y.Z` | the release `vX.Y.Z`, "W98E1KE X.Y.Z". The tag must equal `v` + `version.h`'s version and `RELEASE-NOTES.md` must have the section `## W98E1KE X.Y.Z`, or the workflow stops with an error before it builds. If the release exists, its files are replaced |
| a manual run on a branch | `<version>-dev.<UTC commit time YYYYmmddHHMMSS>.g<short hash>` | the packages as the artifact `w98e1ke-release` only, nothing published |

It has three jobs. `version` reads `version.h` and, for a tag, checks
the tag and the release notes' section. `package` builds in the
container with `E1K_BUILD` set (`tools/build_all.sh`, then
`tools/package_release.sh <label>`: the kit into `dist/`), then runs
`tools/source_archive.sh <label>` (`git archive` of the commit into
`dist/w98e1ke-<label>-source.tar.gz`), writes `dist/SHA256SUMS` and
keeps `dist/` as the artifact `w98e1ke-release`. `publish` runs only for
a pushed tag. It takes the notes from `tools/release_notes.sh <version>`
(the `## W98E1KE <version>` section of `RELEASE-NOTES.md`, without its
heading), adds the installation steps and creates the release with
`gh release create --verify-tag`. A heading that still says "unreleased"
gets a warning in the run, not an error.

A release, then: change the version ("The version" above) and date the
release notes' heading, commit, `git tag vX.Y.Z`, push `main` and the tag.

## `make clean`

Removes `build/`: the driver, the host tests' programs and the kit.
`dist/` (the release packages) is left alone.
