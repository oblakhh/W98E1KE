# Decisions

The decisions that shape W98E1KE, each with its reason, ordered by
topic. The design that follows from them is in [design.md](design.md),
and what is left for later is in [ROADMAP.md](../ROADMAP.md).

## Scope and license

| Decision | Reason |
| --- | --- |
| Windows 98 SE only, as an NDIS 5.0 serialized miniport. | NDIS 5.0 is what Windows 98 SE carries. The first edition, Windows 95 and ME have other NDIS versions and are not tested. |
| QEMU's 82574L (`e1000e`) is supported beside the 82579. The 82574L path is written for QEMU: the errata of the real card are not applied. | Everything above the hardware layer can be debugged in a VM. A real 82574L is roadmap work. |
| MIT for our code. Hardware code is ported from Intel's BSD-3-Clause shared code (FreeBSD's copy). Linux `e1000e` is read and named as the source of a fact, and never copied. | A permissive license, with Linux's knowledge of the hardware and its errata. GPL-2.0 code cannot be copied into an MIT project, and naming the source tells the reader where to look. |
| No DOS driver. DOS boxes reach the network through Windows. | A DOS box under Windows 98 never touches the card (design, "DOS boxes"). |
| The public name is W98E1KE, with short internal names (`e1k_*`, `E1KLOG`, the log prefix `e1k`). | 8.3 names for the tools, and a log prefix the tools parse. |

## Toolchain and build

| Decision | Reason |
| --- | --- |
| Cross-built with MinGW-w64 on Linux, in a pinned container for CI. No MSVC, no Windows DDK. | A free toolchain that builds anywhere and reproducibly ([toolchain.md](toolchain.md)). |
| NDIS calls go through exported functions wherever Windows 98 SE has them (direction 11). The few structure offsets the driver reads are checked at build time and at run time. | MinGW's `ndis.h` follows Windows 2000 and later. The risk sits in a handful of macros, and a Windows-hosted build would not remove the need to check against Windows 98. |
| Our own NDIS 5.0 header, `ndis/ndis5.h`, cross-checked at build time against a repaired copy of MinGW's `ddk/ndis.h`. | MinGW's header does not compile as an NDIS 5.0 miniport header. Declaring only what the driver uses also makes every Windows 98 question visible ([windows98-ndis.md](windows98-ndis.md)). |
| No FPU, MMX or SSE in the driver, although the target CPUs have SSE2. Copies use `rep movs`. | Windows 98 does not save FPU and XMM state for kernel code, and `rep movsb` is fast on the target CPUs. |
| `clflush` and `prefetch` are allowed. | They touch no register state Windows 98 would have to save. Without `clflush` a reset leaves stale breadcrumbs in RAM. |
| Releases are made only from tags. CI builds and tests every push. | A release is a tagged version with its notes ([build.md](build.md), "Releases"). |

## Data path and interrupts

| Decision | Reason |
| --- | --- |
| Copy-based data path, no task offload. | Windows 98's TCP/IP uses no offload, and a copy is cheap against an interrupt and Windows 98's own copies (design, "The data path"). |
| Extended receive descriptors for both families. | It is what Intel's code does on every e1000e part. |
| The interrupt moderation default is low latency (50,000 interrupts a second, `ITR` 78). | It gives the round trip of "off" with the same throughput, and keeps a bound on the interrupt rate under load ([performance.md](performance.md)). |
| Sends pended at `MiniportReset` stay NDIS's. The driver never completes them. | Windows 98 SE's NDIS completes them itself after the reset, and a later `NdisMSendComplete` for one of them faults in NDIS ([windows98-ndis.md](windows98-ndis.md), "Reset"). |
| The kit offers `TCPWIN.REG` (`DefaultRcvWindow` 64240) and its undo, and the INF does not set it. No window scaling. | The receive window is a setting of Windows' TCP/IP for every adapter. Windows 98 SE ignores `Tcp1323Opts` without a hotfix. |

## The 82579 and the management engine

| Decision | Reason |
| --- | --- |
| The NVM is never written, not even the checksum fix-up of Intel's code. | A Windows 98 driver has no business rewriting the platform flash. |
| EEE is off. | Its wake-up costs latency. |
| Link-up work runs at DPC level with a bounded software-flag wait (2 + 10 ms) and a retry at the next link check. | On Windows 98 an NDIS timer runs at the same level, and a work item would break the serialization `core/` relies on. The ME rarely holds the flag (`core/design.md` section 10). |
| Flow control is off on both families. | The ten-hour soak shows no receive overrun without it. |
| The MAC register write arbiter workaround runs whenever `FWSM.FW_VALID` is set. The ownership code stays although the tested board runs with the ME disabled. | An ME "disabled" in the BIOS may still run, and a lost tail write stalls a ring for good. Without `FW_VALID` it costs one flag test per register write. |
| "Link Speed & Duplex" restricts what autonegotiation advertises. Forcing the link happens only with the hidden switch `ForceLink`. | A forced 82579 gets no link against an autonegotiating port, and a link by parallel detection passes no traffic. An autonegotiated link at the chosen speed is what a user picking a speed wants. |
| The D0 check and the D3hot reset at initialization stay as guards. | A disable and enable can hand the function over in D3hot with its registers lost (`core/design.md` section 10, "Re-enable"). |

## Windows 98 integration

| Decision | Reason |
| --- | --- |
| Windows 98 SE without ACPI is the tested configuration. | Without ACPI Windows 98 takes PCI interrupts from the BIOS's `$PIR` table, its best-tested path on boards of this age. |
| `MiniportInitialize` checks that no other device answers inside BAR0 and BAR1 and fails with `NDIS_STATUS_RESOURCE_CONFLICT` on one. | Windows 98 can move a BAR onto a device it does not know, and running there writes into that device ([windows98-ndis.md](windows98-ndis.md), "Resources"). |
| The kit carries `RESERVE.REG` and `RESFREE.REG`, and its README gives Device Manager's steps first. | Users of affected boards get the reservation ready to merge. Windows keeps every reservation in one value, so the file replaces any others. |
| The return from MS-DOS mode is fixed with a registry entry for Windows' own IRQ steering. The kit's README gives it, and neither the INF nor a `.REG` file in the kit sets it. No DOS helper. | Windows never starts the driver in that case, so the driver cannot help. Steering changes how every PCI device gets its interrupt, which is the user's choice. The entry serves one chipset, the only one it is tested on ([windows98-ndis.md](windows98-ndis.md), "The return from MS-DOS mode"). |

## Diagnostics

| Decision | Reason |
| --- | --- |
| The log goes to a ring in memory, and `E1KLOG.EXE` in the kit writes it to a file. No serial log. | It works on any PC and users can attach a log to a report. A hard hang is covered by the breadcrumbs and `E1KPM.EXE` (`ndis/design.md` section 13). |
