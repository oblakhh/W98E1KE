# ndis/

The Windows side of W98E1KE: `W98E1KE.SYS`'s `DriverEntry`, the NDIS
5.0 miniport entry points, resource discovery, the log, delays, and the
NDIS header the driver is compiled against. The hardware knowledge lives
in `core/`, the contracts of this folder are in [design.md](design.md),
and what Windows 98 SE's NDIS provides is
[docs/windows98-ndis.md](../docs/windows98-ndis.md).

It is a full serialized NDIS 5.0 miniport: initialization with shared
memory and the interrupt, receive indication through NDIS's Ethernet
filter, copy-based transmit, the general and 802.3 OIDs, link status
indications, `MiniportReset`, `MiniportCheckForHang`, `MiniportHalt` and
the shutdown handler, and the registry's Advanced properties. It also
has a 50 ms timer that runs a `MiniportHandleInterrupt` NDIS lost, and
`MiniportCheckForHang` retrying the bring-up after a failed reset
(design.md sections 4 and 9), the check that no other device answers
inside BAR0 and BAR1, the log ring and the breadcrumbs.

## Files

| File | What |
| --- | --- |
| `main.c` | `DriverEntry` and the miniport characteristics |
| `adapter.h` | the adapter context and what the files share, and the Windows 98 NDIS internals the breadcrumbs read (docs/windows98-ndis.md) |
| `init.c` | `MiniportInitialize`, `MiniportHalt`, `MiniportReset`, `MiniportCheckForHang`, the shutdown handler, the lost-DPC timer, the registry, resources, shared memory |
| `datapath.c` | the ISR, `MiniportHandleInterrupt`, receive indication, `MiniportTransferData`, `MiniportSend` and send completion, link status indications |
| `oid.c` | `MiniportQueryInformation`, `MiniportSetInformation` |
| `os_ndis.c` | `core/os.h` for Windows 98: registers (BAR0, BAR1's flash registers), delays, log |
| `ndis5.h` | the NDIS 5.0 interface as the driver uses it: types, constants, structures, every NDIS call as an exported function (docs/windows98-ndis.md "Calls and structures") |
| `io.h` | port I/O, 32- and 16-bit MMIO register access, `rdtsc`, without the HAL |
| `delay.c`, `delay.h` | microsecond busy-waits on the TSC, calibrated against PIT channel 2 |
| `log.c`, `log.h` | the log: a ring buffer in the image, and QEMU's debug console, plus the breadcrumbs' placement, header and flushes |
| `crumbs.h` | the breadcrumbs' layout, the contract with `E1KLOG.EXE` and `E1KPM.EXE` (design.md section 13) |
| `bc.h` | the driver's breadcrumb stores: places, nesting, the interrupt flag, the stack |
| `crt.c` | `memcpy`, `memset`, `memmove`, `memcmp`: what gcc may call by itself |
| `w98e1ke.rc` | the version resource, from `include/version.h` |
| `tests/xcheck.py` | `make test`: `ndis5.h`'s constants and layouts against MinGW's `ddk/ndis.h` |

## Build and test

`make` builds `build/win98/W98E1KE.SYS` from this folder and `core/`.
`make test` runs the cross-check of `ndis5.h` and the import audit of the
image among the other tests. The flags and the image's shape are in
[docs/toolchain.md](../docs/toolchain.md), the targets in
[docs/build.md](../docs/build.md).

## Reading the log

In QEMU the debug console (I/O port 0xE9) receives every log line. On
real hardware the lines stay in the ring buffer `e1k_log_ring`
(signature `E1KLOG`) in the driver's `.data`, whose address the driver
writes into its driver key as `LogRing`. `E1KLOG.EXE /o C:\E1K.LOG`
writes the ring to a file, and `/follow SECS` keeps adding new lines
(tools/README.md, design.md section 13). Each line starts with
`e1k [L] `, L the level: E error, W warning, I information, D detail. A
healthy start shows `DriverEntry`, the registry values, the PCI
resources, `PHY id`, `link up`, the line `... up on 82574 ...` or
`... up on pch2 ...`, then `receive indication: block ...` with the
first frame and the packet filter NDIS sets. `MiniportHalt` (a disable, a
shutdown) logs the counters and the statistics OIDs (design.md section
7). Per-frame lines need the registry value `LogPackets` = 1 in the
driver key (design.md section 8).

## Settings

The INF's Advanced properties and the hidden registry switches are
design.md section 8. "Link Speed & Duplex" (`SpeedDuplex`) chooses what
autonegotiation advertises (Auto means every mode, a speed and duplex
means that mode only). The link is still autonegotiated, so the
partner's port must autonegotiate too. Forcing the link with
autonegotiation off is the hidden `ForceLink` = 1 (a string value in the
driver key) with `SpeedDuplex` 1-4. On the 82579 it gives no link
against an autonegotiating port (a known limitation, core/design.md
section 10, "Link modes"). The hidden switches are for debugging and are
absent by default. A start with any of them set logs a `W` line `hidden
registry switches set: ...` naming them.
