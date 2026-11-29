# W98E1KE: guide for coding agents

W98E1KE is an NDIS 5.0 miniport for Windows 98 SE for the Intel
82579LM/V (and QEMU's 82574L), cross-built with MinGW-w64. The rules
are in `CONTRIBUTING.md` and bind you. `docs/design.md` is the
specification: if it disagrees with code, the code is wrong until a
human says otherwise.

## Before you change the driver

1. Windows 98 kernel rules: imports from `NDIS.SYS` only, no CRT, no TLS, no FPU, MMX or SSE.
2. Leave the board's firmware alone: never write the NVM, take the software flag before the PHY, respect the reset block.
3. No code from copyleft licenses (GPL). Reading for behaviour is fine. Ported Intel BSD code keeps its notice.

The rest: the design directions (`docs/design.md`) and the decision log (`docs/decisions.md`).

## Build and test

    make             # build/win98/W98E1KE.SYS (MinGW)
    make test        # host tests of core/, ndis5.h cross-check, import audit, version check
    make tools       # the Windows 98 test programs in build/tools/
    make tools-test  # the host programs and services against each other
    make kit         # build/w98e1ke-<label>.zip, the kit for users
    make docker      # make, make test, make kit in the pinned build container
    make clean

Needs `i686-w64-mingw32-gcc` (the `-win32` variant), gcc, make, python3
and zip, plus Docker for `make docker`. Run `make test` before you call
a change done. The VM loop is `tools/vm/cycle.sh`, then
`tools/vm/netsuite.sh` (`docs/testing.md`).

## Where to look

| For | Read |
| --- | --- |
| The map of all documents | `docs/README.md` |
| The design and the directions (cited by number in code) | `docs/design.md` |
| Why something was decided | `docs/decisions.md` |
| The 82579 and the PCH, the 82574L and QEMU's model | `docs/hw/pch2.md`, `docs/hw/82574.md` |
| Windows 98 SE's NDIS | `docs/windows98-ndis.md` |
| The hardware layer's contracts | `core/design.md` |
| The miniport's contracts, registry settings, log and breadcrumbs | `ndis/design.md` |
| A new NIC family | `docs/adding-a-nic.md` |
| Build, toolchain, set-up, tests | `docs/build.md`, `docs/toolchain.md`, `docs/development.md`, `docs/testing.md` |
| Tuning | `docs/performance.md` |
| The test and diagnostic programs | `tools/README.md`, `tools/vm/README.md` |
| Future work | `ROADMAP.md` |

## Conventions

- Update the documentation in the same change as the code. Facts live
  once, present tense, no dates, no machine or person named, no
  semicolons in running text.
- Before renaming a file or heading, grep for citations. Never renumber
  numbered sections or the directions.
- Text files for Windows 98 have CR LF line ends and 8.3 names.
- Commit subjects name the part (`ndis: ...`, `core: ...`, `docs: ...`).
  Do not push and do not create repositories or releases.
- Private notes, machine names and paths never go into tracked files.
