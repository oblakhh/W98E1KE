# ref/: reference material (not part of the repository)

Everything under `ref/` except this file is gitignored: third-party
sources and documents the project reads but never ships or copies. The
directory is never edited by hand. It is filled by scripts or by copying
files in, and deleting it loses nothing that cannot be fetched again.

| Directory | What | How it gets here |
| --- | --- | --- |
| `linux/` | Linux `drivers/net/ethernet/intel/e1000e/`, tag `v7.3`, commit `c03c1a14507dfaf8b856c2608f9ac216021fc222` (GPL-2.0: read for behaviour only, never copied) | `tools/gen/fetch-refs.sh` |
| `freebsd/` | FreeBSD `sys/dev/e1000/`, tag `release/15.1.0`, commit `96841ea08dcfa84b954a32dc5ae1a26c28966cf4` (Intel's BSD-3 shared code: the source of ported code) | `tools/gen/fetch-refs.sh` |
| `qemu/` | QEMU `hw/net/e1000e*`, `hw/net/e1000x*`, `hw/net/e1000_regs.h`, tag `v11.1.3`, commit `005c61c0ef6f6ae615283440b4bb7be51b2c6ddd` | `tools/gen/fetch-refs.sh` |
| `win98se/` | Files from the Windows 98 SE guest: `NDIS.VXD` (the source of the import audit's export list) and the network INFs | copied from the guest by hand (`docs/windows98-ndis.md`, "Sources") |

What each reference is for, and the Intel datasheets that are kept here
when fetched: `docs/hw/README.md`.
