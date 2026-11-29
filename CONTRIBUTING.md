# Contributing

The rules of W98E1KE: what the code must never do, the style, how to
build and test before a change goes in, how documents are kept, and how
commits are made. They bind everyone, people and coding agents alike.

## Before you change the driver

Two kinds of mistakes don't show up right away, so keep them in mind:

1. **Windows 98 kernel rules** (design direction 2). The driver imports
   only from `NDIS.SYS` (the import audit in `make test` checks every
   name against Windows 98 SE's export list), uses no C runtime and no
   TLS, and uses no instruction that touches FPU, MMX or SSE registers
   (`-mgeneral-regs-only`), because Windows 98 doesn't save that state
   for kernel code. `clflush` and `prefetch` touch no such state and are
   allowed ([docs/toolchain.md](docs/toolchain.md)). A violation often
   loads fine and fails much later, in another program.
2. **Leave the board's firmware alone** (direction 6). Never write the
   NVM, which is part of the board's BIOS flash, take the software flag
   before touching the PHY, and never reset the PHY while `FWSM` blocks
   it.

Everything else is explained where it was decided: the implementation
directions in [docs/design.md](docs/design.md) and the decision log in
[docs/decisions.md](docs/decisions.md).

## Style

- C99, with the existing files as the model. Shell scripts are POSIX
  `sh`, and Python runs with `python3 -I`.
- Files start with `SPDX-License-Identifier: MIT` and `Copyright (c)
  2026 W98E1KE contributors`.
- Every hardware or Windows 98 fact has a source, written down once in
  `docs/hw/` or [docs/windows98-ndis.md](docs/windows98-ndis.md) with
  how it was found.
- The version lives in `include/version.h` only. `make test` checks the
  copies in the INF and the user documents ([docs/build.md](docs/build.md),
  "The version").
- Text files that reach Windows 98 (the INF, BAT files, the kit's TXT
  files) have CR LF line ends and 8.3 upper-case names.
  `install/kit.sh` converts the kit's text files.
- The public name is W98E1KE (the driver `W98E1KE.SYS`, the INF, the
  kit). Internal names are short: the C identifiers (`e1k_*`), the
  tools (`E1KLOG`, `E1KPM`, `E1KWD`), the log prefix `e1k [I]`.

## Build and test before a change

    make             # the driver, build/win98/W98E1KE.SYS
    make test        # host tests, the import audit, the version check
    make tools-test  # the test programs and the host services, on 127.0.0.1
    make kit         # the kit, build/w98e1ke-<version>.zip
    make docker      # make, make test and make kit in the build container

`make test` passes before every commit and `make` stays free of
warnings. [docs/build.md](docs/build.md) says what each target needs.
A change to the data path, the interrupt path or a hardware sequence
also runs the network suite in the VM, and a change below `core/hw/`
for the 82579 needs a real board ([docs/testing.md](docs/testing.md)).

## Documentation

The documents are part of the code. The map is
[docs/README.md](docs/README.md).

- A fact lives in one place, and everything else links to it.
- Present tense, about how things are. No dates, no narrative of how a
  result came about, no logs of test runs.
- No machine, address or person is named. Hardware evidence names the
  class of machine ("an Intel Q77 board with the ME disabled").
- No semicolons in running text.
- A code change and the documentation it affects go into one commit.
- Before renaming a file or a heading, grep for citations and fix them.
  Code comments cite a document by file and section title. Numbered
  sections (`core/design.md`, `ndis/design.md`, `docs/hw/`) and the
  directions are never renumbered.
- Future work goes into [ROADMAP.md](ROADMAP.md), a decision with its
  reason into [docs/decisions.md](docs/decisions.md).

## Commits

Small, one concern each, the subject prefixed by the part: `ndis: ...`,
`core: ...`, `pch2: ...`, `install: ...`, `tools: ...`, `build: ...`,
`ci: ...`, `vm: ...`, `docs: ...`. The message says what and why. Releases
are made from tags only ([docs/build.md](docs/build.md), "Releases").

## Licensing

W98E1KE is under the MIT license (`LICENSE`), and contributions are
accepted under it. Don't copy code under copyleft licenses such as the
GPL. Reading it to learn how the hardware behaves is fine. Code ported
from Intel's BSD shared code keeps Intel's notice.
