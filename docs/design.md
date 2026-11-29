# W98E1KE: design

The design of W98E1KE, an NDIS 5.0 network driver for Windows 98 SE
that runs the Intel 82579LM (and 82579V) Gigabit Ethernet connection of
the Intel 6 and 7 Series chipsets, and the Intel 82574L as the model QEMU
emulates. It is written for developers and reviewers who want the
principles behind the code: what the driver is for, how it is cut into
parts, and why. The decisions with their reasons are in
[decisions.md](decisions.md), future work is in
[ROADMAP.md](../ROADMAP.md). This document is the specification: when it
and the code disagree, the code is wrong until a maintainer decides
otherwise.

Contents:

1. [Goals and scope](#1-goals-and-scope)
2. [The hardware](#2-the-hardware)
3. [Windows 98's network stack](#3-windows-98s-network-stack)
4. [Architecture](#4-architecture)
5. [The data path](#5-the-data-path)
6. [Latency and interrupts](#6-latency-and-interrupts)
7. [What the card offloads](#7-what-the-card-offloads)
8. [DOS boxes](#8-dos-boxes)
9. [Repository layout](#9-repository-layout)
10. [Implementation directions](#10-implementation-directions)
11. [What bit us](#11-what-bit-us)
12. [References](#12-references)

## 1. Goals and scope

| Item | Detail |
| --- | --- |
| Hardware | Intel 82579LM (PCI 8086:1502) and 82579V (8086:1503): the PHY of the LAN controller built into the 6 and 7 Series PCH (Cougar Point, Panther Point), MAC family "pch2lan". Intel 82574L (8086:10D3) for the VM. |
| OS | Windows 98 SE, NDIS 5.0. Windows 98 first edition and Windows ME are not targets. |
| CPU | SSE2 or newer (the 7 Series boards carry Sandy Bridge and Ivy Bridge CPUs). |
| Test machines | A Windows 98 SE QEMU/KVM VM with QEMU's `e1000e` device (82574L) and a real board with the 82579 ([development.md](development.md)). |

**Goals**

1. **Stable TCP/IP.** Windows 98's own TCP/IP over the card: DHCP or a
   static address, web browsing, FTP, ping, tracert, nslookup and the
   like, for days without a hang, a lost interrupt or a leak.
2. **Windows networking (SMB).** File and printer sharing through Client
   for Microsoft Networks, both as client and as server, over NetBIOS on
   TCP/IP (and NetBEUI, which comes for free from NDIS).
3. **Networking in DOS boxes**, as far as Windows 98 allows (section 8).
4. **Low latency, good throughput.** A ping round trip close to the
   wire's, and bulk transfers limited by Windows 98's TCP/IP rather than
   by the driver ([performance.md](performance.md)).
5. **A plain installation.** One INF and one `.SYS`, found by Plug and
   Play or "Add New Hardware", with the usual Advanced properties.

**Not in scope:** real-mode DOS drivers (NDIS 2, packet drivers outside
Windows), Wake-on-LAN, jumbo frames, VLAN tagging, teaming, the
manageability features of AMT (the driver coexists with them, section 2),
Windows 95, 98 first edition, ME, NT.

## 2. The hardware

**The 82579.** The 82579 is only a PHY. The MAC sits in the PCH as PCI
function 00:19.0 and talks to the PHY over two links: PCIe-like
"Kumeran"/LCI for data, SMBus for the management engine when the host is
off or sleeps. The MAC's register set is the e1000 family's (descriptor
rings, `CTRL`, `STATUS`, `RCTL`, `TCTL`, `ICR`/`IMS`, `RAL`/`RAH`, `MTA`,
`MDIC`), so most of the driver is shared with the 82574L. What is
special to the PCH (family "pch2lan" in Intel's shared code):

- **The NVM** is a region of the platform's SPI flash, shared with the
  BIOS and the management engine and reached through the flash
  registers of BAR1, not through `EERD`.
- **Ownership.** The host driver, the management engine (ME, AMT on the
  "LM" parts) and the hardware arbitrate for the PHY and the NVM through
  the software flag in `EXTCNF_CTRL` and through `FWSM`. While the ME
  owns the PHY, the driver must not reset it (`FWSM.RSPCIPHY`).
- **PHY access** goes through `MDIC` with the PHY's page register
  ("BM"/"HV" pages). The PHY may be inaccessible after power-on until
  the driver toggles `LANPHYPC`, and some PHY settings are lost on
  every PHY reset and must be rewritten.
- **Workarounds** that Intel's shared code applies to the 82579: the K1
  power state configured by link speed, the MSE threshold and the
  "drop link after TX scrambler" setting, the jumbo-frame workaround run
  with "off" for standard frames, Energy Efficient Ethernet (LPI)
  configuration, gating of the automatic PHY configuration around
  resets, and the PHY's copies of the receive addresses.

**The 82574L** is a standalone PCIe MAC+PHY with a normal EEPROM. QEMU's
`e1000e` device emulates it, including the descriptor formats, the
interrupt registers and `MDIC`, but none of the PCH's flash, ownership
or PHY quirks. It exists in this project to debug everything above the
hardware layer in a VM.

The registers, sequences and workarounds of both parts are in
[hw/pch2.md](hw/pch2.md) and [hw/82574.md](hw/82574.md). How to add
another family of the e1000e line is in [adding-a-nic.md](adding-a-nic.md).

## 3. Windows 98's network stack

Windows 98 SE carries NDIS 5.0 in `NDIS.VXD`. Miniport drivers are
32-bit PE images (`.SYS`) that import only from `NDIS.SYS`, which
`NDIS.VXD` provides. It is the same binary interface as on Windows 2000.
Protocols above it are of mixed age: TCP/IP (`VTCP.386`, `VIP.386` and
friends), NetBEUI and IPX/SPX are NDIS 3.1-era protocols, and NDIS
translates the miniport's indications for them. Which interfaces the
Windows 98 SE NDIS really supports, and what it does differently from
Windows 2000's, is in [windows98-ndis.md](windows98-ndis.md).

The facts the design relies on:

- A miniport registers with `NdisMRegisterMiniport` as version 5.0 and
  is "serialized": NDIS calls it one request at a time and queues sends.
- The INF installs it with `DevLoader=*ndis`, `DeviceVxDs=<name>.sys`
  and `HKR,NDIS,MajorNdisVersion` 5.
- Windows 98's TCP/IP does not use task offload (checksum or segmentation
  offload). It computes checksums itself.

## 4. Architecture

```
  Windows 98 SE protocols (TCP/IP, NetBEUI, IPX, packet-driver shims)
                         │ NDIS 3.1 / 4 / 5 protocol interface
                    NDIS.VXD (wrapper)
                         │ NDIS 5.0 miniport interface
  ┌──────────────────────┴─────────────────────────────┐
  │ W98E1KE.SYS                                         │
  │  ndis/   miniport entry points, OIDs, resources,    │
  │          shared memory, interrupt, timers, log      │
  │  core/   rings, filters, link, statistics           │  ← portable C,
  │  core/hw MAC + PHY per family:                      │    host-testable
  │          pch2 (82579), 82574 (QEMU)                 │
  └──────────────────────┬─────────────────────────────┘
                         │ MMIO (BAR0), flash (BAR1), DMA
                 PCH LAN controller + 82579 PHY
```

- **One binary**, `W98E1KE.SYS`, an NDIS 5.0 serialized miniport. No
  VxD of our own, and no helper program it needs to run. The diagnostic
  programs of the kit (`E1KLOG.EXE`, `E1KPM.EXE`, `tools/README.md`) only
  read what the driver leaves in memory.
- **`core/`** knows the hardware and the descriptor rings but nothing of
  NDIS. It reaches the OS through a narrow interface (`core/os.h`:
  register access, delays, log, memory barriers), which `ndis/`
  implements for Windows and the host tests implement with a register
  model. It is compiled by the host's gcc for `make test` and by MinGW
  for the driver.
- **`core/hw/`** holds one file set per family behind a table of
  operations (reset, init PHY, read MAC address, set up link, check
  link, ...): `pch2` for the 82579, `82574` for the VM.
- **`ndis/`** is the Windows side: `DriverEntry`, the miniport
  characteristics, resource discovery, shared memory, the interrupt, the
  OIDs, the timer and the log.

## 5. The data path

**Receive.** A ring of 256 extended receive descriptors (`RFCTL.EXTEN`,
the format Intel's code uses on every e1000e part, [hw/pch2.md](hw/pch2.md)), each with a 2 KiB buffer in one
block of shared memory (`NdisMAllocateSharedMemory`, cached). At every
`MiniportHandleInterrupt`, whatever the causes say, the driver walks the
completed descriptors and indicates each good frame through NDIS's
Ethernet filter (`NdisMEthIndicateReceive`'s work, direction 11), the
whole frame as look-ahead, then one indication complete per batch. The
protocols copy what they keep during the call (`MiniportTransferData`
copies from the same buffer), and the buffer goes straight back to the
ring. Bad frames (CRC, length, alignment) are counted and
dropped in hardware.

**Transmit.** `MiniportSend` (the NDIS 3-style send handler: no
per-packet out-of-band data to manage) takes one packet at a time. The
packet is copied into a 2 KiB buffer of a 256-entry transmit ring (one
descriptor per frame), and completed with `NdisMSendComplete` when its
descriptor is written back. A full ring answers `NDIS_STATUS_RESOURCES`
and NDIS queues the packet until `NdisMSendResourcesAvailable`. Short frames are padded by the hardware.

**Why copy.** A 1514-byte copy costs a few hundred nanoseconds on the
target CPUs, which is small against an interrupt's cost and against
Windows 98's own copies, while the alternatives on Windows 98 (map
registers and scatter/gather for transmit, `NdisMIndicateReceivePacket`
and buffer ownership for receive) bring more code, more states and
interfaces of unproven quality on this NDIS. Direction 3 says when this is
revisited.

**Copies** use `rep movsd`/`rep movsb` and no SSE: kernel code on Windows
98 must not touch the FPU or XMM state, which belongs to the interrupted
thread (direction 2). On Ivy Bridge `rep movsb` runs at full speed
("enhanced rep movsb"). `prefetch` instructions are allowed because they
touch no register state.

## 6. Latency and interrupts

The interrupt is the PCI INTx line of the controller, possibly shared,
because Windows 98 has no MSI. The ISR (`MiniportISR`) reads `ICR`, which also
acknowledges it, claims the interrupt only if one of our causes is set,
masks the controller with `IMC` and defers to `MiniportHandleInterrupt`,
which reclaims transmit descriptors, indicates received frames, handles
link changes, and unmasks with `IMS`.

Low latency comes from interrupt moderation set for it: the receive
delay timers (`RDTR`, `RADV`) are off, and the interrupt throttle
(`ITR`) caps the rate at 50,000 interrupts a second by default ("low
latency", one interrupt at most every 20 µs). The value is an Advanced
property ("Interrupt moderation": off, low latency, balanced at
20,000/s, high throughput at 8,000/s). The round trip of a ping follows
`ITR`, while TCP throughput with Windows 98's default socket buffers
does not: it is bound by Windows 98's TCP window. Low latency is the
default because it gives the round trip of "off" with the interrupt
rate still bounded under load, a protection that "off" lacks. The
measurements behind this, and Windows 98's TCP window with the kit's
`TCPWIN.REG`, are in [performance.md](performance.md).

Link changes raise `LSC`. The driver then reads the resolved speed and duplex,
runs the family's link-up workarounds (the 82579's K1 and EEE settings)
and tells NDIS with `NDIS_STATUS_MEDIA_CONNECT` or `_DISCONNECT`.

`MiniportCheckForHang` (every 2 s) detects a stalled transmit ring (a
descriptor not written back for more than 2 s with the link up) and
asks NDIS for a reset. `MiniportReset` brings the controller back without
a reboot, and after a failed one `MiniportCheckForHang` retries the
bring-up (`ndis/design.md` section 9).

Windows 98 SE's NDIS can leave a `MiniportHandleInterrupt` the ISR
queued unrun for a long time ([windows98-ndis.md](windows98-ndis.md),
"The miniport lock, the DPC and timers"), which on a level-triggered
line would keep the controller masked. A 50 ms NDIS timer runs a
`MiniportHandleInterrupt` that has waited over 20 ms, and
`MiniportCheckForHang` does as a backstop (`ndis/design.md` section 4).
On a Q77 board this turns stalls of seconds into delays of 20 to 250 ms.

## 7. What the card offloads

The hardware features that help Windows 98:

| Feature | Use |
| --- | --- |
| Address filtering | Unicast through `RAR[0]`, multicast through the 4096-bit hash table (`MTA`), broadcast and promiscuous by `RCTL` bits: only frames for this host raise an interrupt. |
| CRC | Generated on transmit, checked and stripped on receive (`RCTL.SECRC`). |
| Padding | Short frames padded to 60 bytes on transmit. |
| Interrupt moderation | `ITR`, "Latency and interrupts" above. |
| Statistics | The MAC's counters (`CRCERRS`, `MPC`, `COLC`, ...) answer the statistics OIDs. |
| Receive checksum check | Not used: the hardware can check IP and TCP/UDP checksums, but Windows 98's TCP/IP has no interface to accept the result and checks again. |
| Checksum and segmentation offload on transmit | Not used: Windows 98's TCP/IP never asks for it (section 3). |
| Flow control (pause frames) | Off: no pause advertised or sent, as on the 82574L path (`core/design.md` sections 9 and 10). The ten-hour soak on a Q77 board shows no receive overrun without it. |
| Energy Efficient Ethernet | Off on the 82579: its wake-up costs latency (`core/design.md` section 10). |

## 8. DOS boxes

There is no contradiction between "networking in the DOS box" and "no
DOS drivers": a DOS box under Windows 98 reaches the network through
Windows, never through the card, so the driver serves it like any other
protocol.

- **Shared drives** mapped in Windows (`net use`, Explorer) are drives in
  every DOS box: works through Client for Microsoft Networks, nothing to do
  in the driver.
- **DOS TCP/IP programs** (mTCP, WATTCP programs, Arachne, ...) speak the
  packet driver interface. A packet-driver shim for Windows 9x (for
  example NDIS3PKT: a VxD that binds to NDIS as a protocol, plus a DOS
  TSR) gives each DOS box one. The DOS program runs its own TCP/IP with its
  own IP address beside Windows'. The driver's part is correct behaviour
  with several bound protocols and the receive filter (promiscuous and
  multicast requests from a second protocol). No shim is tested: the
  only one known that binds to NDIS 3 and later survives as a
  time-limited demo without source. Several bound protocols are tested
  with NetBEUI beside TCP/IP instead.
- **Winsock from DOS programs** does not exist on Windows 98, so this is
  not possible.

## 9. Repository layout

| Path | What |
| --- | --- |
| `core/` | portable hardware layer: rings, filters, link, with `core/hw/` per family and `core/tests/` for the host tests and register models |
| `ndis/` | the NDIS 5.0 miniport |
| `include/` | `version.h` and headers shared by the parts |
| `install/` | the INF, the user documents, the kit script |
| `tools/` | `vm/` (VM scripts), `win98/` (guest test and diagnostic programs), `dos/` (`E1KPM.EXE`), `linux/` (host counterparts, the reference dump), `gen/` (checkers: imports, version), `common/` (the breadcrumbs' decoder the tools share), the build helpers (`tools/README.md`) |
| `mk/` | the Makefile's parts |
| `docker/`, `.github/` | build image, CI and release workflows |
| `docs/` | this documentation (`docs/README.md` is the map) |
| `ref/` | reference clones, gitignored (`tools/gen/fetch-refs.sh`) |
| `tmp/`, `build/` | scratch and build output, gitignored |

## 10. Implementation directions

Code comments cite these by number. They are never renumbered.

1. **NDIS 5.0, serialized, one binary.** Only miniport interfaces that
   Windows 98 SE's NDIS provides: no deserialized mode, no intermediate
   driver, no VxD.
2. **Kernel code hygiene.** Imports only from `NDIS.SYS`, checked by
   the import audit against Windows 98 SE's export list. No CRT. No FPU,
   MMX or SSE instructions in the driver (`-mgeneral-regs-only`): Windows
   98 does not save that state for kernel code. No TLS, no C++.
3. **Copy-based data path** ("The data path" above). Revisited only when
   a measurement shows the copies limit latency or throughput
   ([performance.md](performance.md), "The copy path").
4. **`core/` knows no NDIS** and compiles with the host's gcc. Everything
   OS-specific goes through `core/os.h`.
5. **Hardware sequences follow Intel's shared code** (`ref/`, pinned) step
   by step, and a deviation is written down in the family's `design.md`
   with its reason. Linux `e1000e` (GPL-2.0) is read for behaviour and
   errata. No code is copied from it, because its license is
   incompatible with ours (MIT). Code ported from Intel's shared code
   (BSD-3-Clause, FreeBSD's copy) keeps Intel's notice.
6. **Never fight the management engine.** Before touching the PHY the
   driver takes the software flag (NVM reads are arbitrated by the flash
   controller itself, [hw/pch2.md](hw/pch2.md)). It never resets the PHY while
   `FWSM` blocks it, and a timeout logs the ownership registers. The driver
   never writes the NVM, not even the checksum fix-up Intel's code
   applies to word 0x19.
7. **Every wait has a timeout** and logs the registers it waited on.
8. **Interrupts are cheap and short.** The ISR reads `ICR`, masks, and
   returns. All work happens in `MiniportHandleInterrupt`.
9. **Settings come from the registry** through the INF's Advanced
   properties. Nothing is hard-coded that a user may need to change.
10. **The VM never replaces real hardware** for anything the 82579 does
    differently from the 82574L. A VM result is evidence for the layers
    above `core/hw/` only.
11. **Binary-compatible NDIS calls.** Where MinGW's `ndis.h` defines an
    NDIS call as a macro that reaches into NDIS's or the kernel's
    structures (`NdisMEthIndicateReceive`, `NdisMSendComplete`,
    `NdisQueryBuffer`, ...) and Windows 98 SE's `NDIS.SYS` exports a
    function of that name, the driver calls the function, through
    `ndis/ndis5.h` (our own declarations), as the Windows 98 DDK's
    `BINARY_COMPATIBLE` build does. Where Windows 98 SE exports no such
    function (`NdisMEthIndicateReceive`), the driver calls the filter
    function NDIS does export (`EthFilterDprIndicateReceive`) with the
    miniport block's field, and checks at runtime that the block's
    handler is that function. A structure the driver still reads directly
    has its offsets checked at build time (`ndis/tests/xcheck.py`) and
    recorded in [windows98-ndis.md](windows98-ndis.md), "The miniport
    block".

## 11. What bit us

What turned out harder than foreseen, each with where its answer lives:

- **MinGW's NDIS header describes Windows 2000.** Several of its macros
  reach into structures that differ on Windows 98 SE. The driver has its
  own `ndis/ndis5.h`, calls exported functions (direction 11), and
  checks the few offsets it reads at build time and at run time
  ([windows98-ndis.md](windows98-ndis.md)).
- **Windows 98 places a BAR over a device it does not know about.**
  Without ACPI it knows no motherboard ranges, and a disable and enable
  can move the adapter onto one. The driver refuses such resources
  (`core/design.md` section 2) and the kit's `RESERVE.REG` keeps Windows
  off the range ([windows98-ndis.md](windows98-ndis.md), "Resources").
- **NDIS leaves a queued `MiniportHandleInterrupt` unrun.** The 50 ms
  lost-DPC timer answers it ("Latency and interrupts" above,
  `ndis/design.md` section 4).
- **Windows 98's TCP window, not the driver, bounds downloads**
  ([performance.md](performance.md), "TCP window").
- **A disk in PIO mode starves the network** for seconds while Windows
  writes its cache back ([performance.md](performance.md), "Disk").

Not met so far, and kept in the code for other boards: a PHY that is
inaccessible after power-on (the `LANPHYPC` toggle), a running
management engine (the ownership code, direction 6), a BIOS without
usable IRQ routing ([ROADMAP.md](../ROADMAP.md)).

## 12. References

- Intel's shared e1000 code as published in FreeBSD (`sys/dev/e1000/`,
  BSD-3-Clause): `e1000_ich8lan.c`, `e1000_82571.c`, `e1000_phy.c`, the
  source of ported code.
- Linux `drivers/net/ethernet/intel/e1000e/` (GPL-2.0, pinned in
  `docs/hw/README.md`): the main reference for what the hardware needs,
  including the errata fixes of the last decade. Read for behaviour and
  errata, never copied (direction 5).
- Intel datasheets: 82579 GbE PHY, 7 Series PCH (Panther Point), 82574
  GbE controller, and the PCIe GbE controllers' software developer's
  manual.
- The Windows 98 DDK's NDIS documentation and sample INFs, and
  MinGW-w64's `ddk/ndis.h`.
- QEMU's `hw/net/e1000e_core.c`: what the emulated 82574L does and does
  not do.
