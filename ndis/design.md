# ndis/ design

The contracts of the Windows side of W98E1KE: the entry points and what
each does, the NDIS header, I/O without the HAL, delays, the log, the OS
interface of `core/`, memory, interrupts, receive indication, transmit,
the OIDs and the configuration. The facts about Windows 98 SE's NDIS these
rest on are in [docs/windows98-ndis.md](../docs/windows98-ndis.md), the
toolchain facts in [docs/toolchain.md](../docs/toolchain.md), the
hardware layer in [core/design.md](../core/design.md). Design directions
are cited by number from [docs/design.md](../docs/design.md)
"Implementation directions".

Contents: 1. Entry points, 2. Initialization and teardown, 3. Memory,
4. Interrupts, 5. Receive indication, 6. Transmit, 7. OIDs,
8. Configuration, 9. Reset and the hang check, 10. The NDIS header,
11. I/O without the HAL, 12. Delays, 13. Log, 14. The OS interface of
core/, 15. Rules for code in this folder.

## 1. Entry points

`DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING)` (`main.c`), stdcall, is the
image's entry point: `log_init`, a log line with the version and the
image's load address, `delay_init`, `NdisInitializeWrapper`, then
`NdisMRegisterMiniport` with NDIS 5.0 characteristics (96 bytes). On
failure it calls `NdisTerminateWrapper` and returns the status.

The characteristics (direction 1: serialized, NDIS 5.0):

| Handler | Function | File |
| --- | --- | --- |
| `InitializeHandler` | `e1k_initialize` | `init.c` |
| `HaltHandler` | `e1k_halt` | `init.c` |
| `ResetHandler` | `e1k_reset` | `init.c` |
| `CheckForHangHandler` | `e1k_check_for_hang` | `init.c` |
| `ISRHandler`, `HandleInterruptHandler` | `e1k_isr`, `e1k_handle_interrupt` | `datapath.c` |
| `SendHandler` (NDIS 3 style, one packet) | `e1k_send` | `datapath.c` |
| `TransferDataHandler` | `e1k_transfer_data` | `datapath.c` |
| `QueryInformationHandler`, `SetInformationHandler` | `e1k_query`, `e1k_set` | `oid.c` |
| `DisableInterruptHandler`, `EnableInterruptHandler`, `ReconfigureHandler`, `SendPacketsHandler`, `ReturnPacketHandler`, `AllocateCompleteHandler`, the 5.0 connection-oriented handlers | NULL | |

The driver uses `SendHandler`, not `SendPacketsHandler`: one packet per
call, with no out-of-band packet data to reach into. Because the miniport
is serialized, NDIS never runs two of these handlers at once, nor any of
them during `MiniportHandleInterrupt`. Only the ISR runs beside them
(section 4). The one other callback is the lost-DPC timer (`e1k_timer`,
`init.c`, section 4), which NDIS runs under the same miniport lock. The
adapter context (`adapter_t`, `adapter.h`) comes from
`NdisAllocateMemory`.

## 2. Initialization and teardown

**`MiniportInitialize`** (`e1k_initialize`), in order. Every failure is
logged with its status and undoes what was done (`release_adapter`):

1. `NdisMedium802_3` from the offered media, else
   `NDIS_STATUS_UNSUPPORTED_MEDIA`.
2. The adapter context, zeroed, with look-ahead 1500.
3. The registry (section 8).
4. The resources: `NdisReadPciSlotInformation` of the first 24 bytes of
   configuration space. If the command register lacks memory space or bus
   mastering, both are set with `NdisWritePciSlotInformation` and logged
   (QEMU receives nothing without bus mastering). Then
   `NdisMQueryAdapterResources`: BAR0 is the memory range whose start
   equals configuration register 0x10, at least 128 KiB, BAR1 the one
   whose start equals register 0x14 (a memory BAR), plus an interrupt.
5. `e1k_hw_attach` by PCI ID (an unknown device fails with
   `NDIS_STATUS_ADAPTER_NOT_FOUND`).
6. `NdisMSetAttributesEx(handle, adapter, 2, NDIS_ATTRIBUTE_BUS_MASTER,
   NdisInterfacePci)`: a serialized bus master, `CheckForHang` every 2 s.
   Then `e1k_pci_power_up` (core/design.md section 2, "PCI power
   state"): `PMCSR` logged, the function put into D0 with its header
   restored if Windows left it in another state (a guard: Windows
   leaves the 82579 in D0 at a disable and enable, core/design.md
   section 10, "Re-enable"). A failure is logged and the bring-up goes
   on.
7. `NdisMMapIoSpace` of BAR0, then `e1k_pci_bar_check` of it before the
   first register access (core/design.md section 2, "Another decoder in
   a BAR"): after a disable and enable Windows 98 may place BAR0 over a
   device it does not know about (docs/windows98-ndis.md "Resources").
   On a conflict
   `NdisWriteErrorLogEntry(NDIS_ERROR_CODE_RESOURCE_CONFLICT, 2, address,
   length)` and `NDIS_STATUS_RESOURCE_CONFLICT`: the adapter stays down
   rather than write into the other device. For the pch2 family also
   BAR1, the PCH's flash registers through which `core/` reads the NVM
   (docs/hw/pch2.md section 6), mapped and checked the same way. Without
   a BAR1 among the resources this is logged and the first
   `e1k_hw_reset` fails.
8. Shared memory (section 3).
9. `e1k_hw_reset`, `e1k_hw_read_mac_addr`. The registry's `NetworkAddress`
   replaces the address in use. Then the bring-up: reset, `e1k_hw_init`,
   the rings, the filter (`RCTL` last, packet filter 0 until NDIS sets
   one).
10. `NdisMRegisterInterrupt` (vector and level from the resources,
    `RequestIsr` TRUE, shared, level-sensitive), then
    `NdisMRegisterAdapterShutdownHandler`.
11. The link: `e1k_link_update` every 100 ms (`NdisMSleep`) until it is up
    or 5 s have passed, so that the first DHCP request finds the link up
    (autonegotiation takes 2 to 3 s on real PHYs, 0.5 s in QEMU). A `D`
    line gives the time it took, a `W` line says when it ran out. The
    result is the media state NDIS gets from
    `OID_GEN_MEDIA_CONNECT_STATUS`, and no status is indicated during
    initialization.
12. Interrupts on (section 4) and `LSC` raised through `ICS`, so that
    `MiniportHandleInterrupt` reads the link once more (QEMU raises no `LSC`
    after a reset, docs/hw/82574.md section 7).
13. The lost-DPC timer (section 4): a free static slot,
    `NdisMInitializeTimer`, an `I` line `NDIS layout: ...` that checks
    the offsets of docs/windows98-ndis.md ("The miniport lock, the DPC
    and timers") against this adapter (the block's
    interrupt pointer is ours, the interrupt's block pointer is the
    handle, the timer holds our function, context and block), then
    `NdisMSetPeriodicTimer` of 50 ms. With all four slots taken (four
    adapters) a `W` line says that only `MiniportCheckForHang` runs lost
    `MiniportHandleInterrupt`s.
14. One `I` line: version, family, address, IRQ, `ITR`, speed and duplex.

**`MiniportHalt`** (`e1k_halt`) logs the counters, stops the lost-DPC
timer (its slot forgets the adapter first, then `NdisMCancelTimer`,
section 4), logs the statistics OIDs as `e1k_query` answers them
(section 7), and calls `release_adapter`: whenever the controller was
brought up, also after the shutdown handler or a failed reset,
interrupts masked and `e1k_hw_stop` (receive and transmit off, global
reset, `DRV_LOAD` cleared), `NdisMDeregisterInterrupt`,
`NdisMDeregisterAdapterShutdownHandler`, the shared memory freed (and
the map registers, if they were allocated), BAR1 and BAR0 unmapped, the
context freed. NDIS halts the adapter for Device Manager's disable and
for removal. An enable is a new `MiniportInitialize`.

**The shutdown handler** (`e1k_shutdown`) runs when Windows shuts down,
possibly at a raised IRQL. It makes no NDIS call. It masks the
controller's interrupts (`IMC`) before it clears `irq_enabled`, marks the
adapter stopped (section 9) and runs `e1k_hw_stop`, so no DMA runs into
memory the next system owns. Windows 98 SE's NDIS also calls it right
before `MiniportHalt` when Device Manager disables the adapter (the log
shows `shutdown: controller stopped`, then `MiniportHalt`), so the halt
finds the controller already stopped and stops it once more, which is
harmless.

## 3. Memory

All descriptor and buffer memory is `NdisMAllocateSharedMemory`, cached
(x86 DMA is coherent, so nothing is flushed): one block of 4 KiB for the 256
receive descriptors, one for the 256 transmit descriptors, and 32 chunks
of 32 KiB, each holding 16 buffers of 2 KiB (16 chunks for receive, 16 for
transmit), so that no allocation asks for more than 32 KiB of physically
contiguous memory. That is 1 MiB and 8 KiB in all. Every block must lie below
4 GiB and be 128-byte aligned, else initialization fails. Whether a
DMA adapter (`NdisMAllocateMapRegisters`) must exist first is tried at run
time: the first block is allocated without, and if that fails, map registers
are allocated (channel 0, 32-bit, one register, 2 KiB) and the block
tried again. Windows 98 SE needs no map registers
(docs/windows98-ndis.md "DMA memory").

## 4. Interrupts

The interrupt is the controller's INTx line, level-sensitive and possibly
shared (docs/design.md "Latency and interrupts"). The ISR and `MiniportHandleInterrupt` share two
words of the context: `irq_enabled`, the causes unmasked (0 while the
driver holds the controller masked), and `icr_pending`, the causes the
ISR read.

**`MiniportISR`** (`e1k_isr`, direction 8): if `irq_enabled` is 0 the
interrupt is not ours and `ICR` is not read, because a call for another
device on the shared line would otherwise consume our latched causes
(`ICR` clears on read, masked causes included, docs/hw/82574.md section
7). Otherwise it reads `ICR`, and the interrupt is ours only if `ICR`
has a cause we enabled (`INT_ASSERTED` alone proves nothing: QEMU sets it
for masked causes). When it is ours, the ISR writes `IMC` all and flushes
it by a read of `STATUS` (FreeBSD's `E1000_WRITE_FLUSH` after its `IMC`,
while Linux (docs/hw/README.md) masks inside the
`ICR` read itself with auto-mask). So the controller has deasserted INTx
before NDIS ends the interrupt, and the level-triggered line does not
fire once more for an ISR that then says "not ours". Then `irq_enabled`
becomes 0, the causes are OR-ed into `icr_pending` (`lock or`),
`dpc_pending` is set, the interrupt is recognized and
`MiniportHandleInterrupt` queued. The ISR does not log, but it keeps its
own breadcrumbs (section 13).

**A line nobody claims.** `IMS` set while `irq_enabled` is 0 must never
happen. On the level-triggered line it would be an interrupt the ISR
never claims, firing without end (a frozen PC). The ISR counts the calls
it gets while the driver holds the controller masked. At the 64th in a
row (and every 256 after), outside a reset, a stop and the shutdown
handler (`hw_busy`, `stopped`), it reads `IMS` once: set, it masks the
controller, takes `ICR` into `icr_pending`, claims the interrupt and
queues `MiniportHandleInterrupt`. `MiniportCheckForHang` logs each such
event in a `W` line (`breadcrumbs: ISR found IMS ... set while masked`).

**`MiniportHandleInterrupt`** (`e1k_handle_interrupt`) takes
`icr_pending` with `xchg`. On `LSC` or `RXSEQ` it runs `e1k_link_update`
and indicates a change (section 5's status calls, and the family's link-up
work runs inside it, below). Then it completes
finished sends (section 6) and walks the receive ring (section 5), both by
`DD` whatever the causes say, since a cause can be lost to an `ICR` read
the driver did not make for itself. `RXO` counts as a receive without
buffer and writes `RDT` once more even if no descriptor was done (a lost
tail write would otherwise stall receive). Last, interrupts go back on. A
`MiniportHandleInterrupt` that finds the adapter stopped (section 9)
returns at once and leaves interrupts off.

**A lost `MiniportHandleInterrupt`.** Should NDIS not run a
`MiniportHandleInterrupt` the ISR queued, the controller would stay
masked for good. Windows 98 SE's NDIS can drop or defer one, and the
VMM can run its event late (docs/windows98-ndis.md "The miniport lock,
the DPC and timers"): a Q77 board whose disk ran in PIO mode had them
wait up to 250 ms under load. Two things run its body (`e1k_dpc_body`)
in its place:

- **The lost-DPC timer** (`e1k_timer`, `init.c`), an
  `NdisMSetPeriodicTimer` of `E1K_TIMER_MS` (50 ms, with real intervals
  of 44 to 76 ms and a few up to 0.6 s while Windows starts). NDIS runs
  it under the miniport lock, as
  the other handlers (the lock byte reads 1 and its holder tag is
  `ndisMTimerDpc`'s inside it). When `dpc_pending` is set, the controller
  masked and no reset running, and the ISR set `dpc_pending` more than
  `E1K_LOST_DPC_US` (20 ms) ago by the TSC (`dpc_pending_tsc`, stamped by
  every claim, which needs the controller unmasked, and by the first heal
  of a wait), the timer records NDIS's state in the breadcrumbs (section
  13), runs the body, counts it (`lost_fast`) and logs the first eight
  as `W` lines `timer: HandleInterrupt lost for N us, run here ...` with
  the block's flags, lock, holder tag, DPC queue and the interrupt's DPC
  state. So a lost one costs 20 to 70 ms instead of seconds. The timer
  does nothing on a stopped adapter or after its slot forgot the adapter
  (`tmr_idle`). As any holder of the lock, the timer's call also makes
  NDIS hand on its deferred work afterwards, so a request NDIS deferred
  for the lock goes on to `MiniportHandleInterrupt` within a period
  without the driver's help (the holder tag tells the two apart).
- **`MiniportCheckForHang`**, the backstop: when `dpc_pending` has stood
  with the controller masked and no `MiniportHandleInterrupt` at all for
  one whole period (2 to 4 s), it records the same state and runs the
  body (`lost_dpcs`).

A recovery runs the body under the miniport lock like
`MiniportHandleInterrupt` itself. If NDIS runs the queued call later after
all, it finds nothing pending and only turns interrupts on again. Each
change of the counts is a `W` line of `MiniportCheckForHang`
(`breadcrumbs: N lost HandleInterrupts run (M by the timer) ...`).

The timer's storage (`NDIS_MINIPORT_TIMER` and the adapter pointer) is a
static slot (`e1k_slots`, four), not part of `adapter_t`: NDIS may still
hold a call of the timer queued as deferred work when `MiniportHalt`
frees the context, and the call then finds the slot's adapter NULL and does
nothing. `MiniportHalt` clears the slot's pointer before
`NdisMCancelTimer`. The shutdown handler makes no NDIS call, so it does
not cancel the timer. It marks the adapter stopped and the timer idles
until `MiniportHalt` (Device Manager's disable) or the end of Windows.
`MiniportReset` needs nothing: the timer cannot run during it (the
lock), and after a failed one it finds the adapter stopped. An idle
callback between the shutdown handler and the halt is normal at a
disable. `DebugLoseDpc` (section 8) makes the ISR drop the request on
purpose, to test the recovery: the waits are then 24 to 73 ms.

**On and off** (`e1k_irq_on`, `e1k_irq_off`) run their two writes
(`irq_enabled`, then `IMS` or `IMC`, the `IMC` flushed) through
`NdisMSynchronizeWithInterrupt`, so the ISR never sees the controller
unmasked with `irq_enabled` 0, which on a level-triggered line would be
an interrupt nobody claims. Windows 98 SE's NDIS runs the function with
the CPU's interrupts on and the adapter's IRQ masked at the 8259
(docs/windows98-ndis.md "The miniport lock, the DPC and timers").
The function also clears the interrupt flag itself around the two
writes, so the rule holds whatever NDIS does. Before
`NdisMRegisterInterrupt` they run directly. On a stopped adapter "on"
does nothing.

**Moderation**: `ITR` from the registry (section 8), `RDTR` and `RADV` 0
(core/design.md section 5).

**The link-up work at DPC level.** On the 82579 a link-up runs about a
dozen PHY accesses under the software flag the ME may hold
(docs/hw/pch2.md section 11). It stays in `MiniportHandleInterrupt` and
`MiniportCheckForHang`: on Windows 98 an NDIS timer callback runs at the
same level, and a work item would run beside the serialized handlers. So
`core/` bounds the wait instead (core/design.md section 10, "Busy
waits"): about 5 ms, at most about 17 ms. If the flag stays busy the
work is left pending and done by the next `e1k_link_update`, at the
latest by the next `MiniportCheckForHang` 2 s later. The media state is
indicated at once either way. `MiniportReset`, halt and shutdown keep
the references' longer timeouts (normally under 100 ms on the 82579).

## 5. Receive indication

NDIS's `NdisMEthIndicateReceive` and `NdisMEthIndicateReceiveComplete`
are macros through the adapter's `NDIS_MINIPORT_BLOCK`, with no function
of that name on Windows 98 SE (docs/windows98-ndis.md "The miniport
block"). The driver instead:

1. Before the first indication of each batch, reads `EthDB`,
   `EthRxIndicateHandler` and `EthRxCompleteHandler` at `E1K_MB_ETH_DB`
   (0xD8), `E1K_MB_ETH_RX_INDICATE` (0x164), `E1K_MB_ETH_RX_COMPLETE`
   (0x170), and requires the two handlers to be the addresses of the
   imported `EthFilterDprIndicateReceive` and
   `EthFilterDprIndicateReceiveComplete` and `EthDB` to be non-null. It logs
   the result the first time and whenever it changes: `I` when it holds,
   `E` with the three values when not, and then every good frame of the
   batch is dropped and counted as a receive error.
2. For each descriptor with `DD`, in ring order, up to one ring's worth: a
   frame without `EOP`, with a frame error, shorter than 14 bytes or longer
   than 1514 is counted and dropped, and with packet filter 0 it is dropped.
   Otherwise the driver calls `EthFilterDprIndicateReceive(EthDB,
   &rx_cur, frame, frame, 14, frame + 14, length − 14, length − 14)`:
   the whole frame as look-ahead.
   `EthDB` is read again for every frame, not cached: NDIS may recreate the
   filter. The descriptor is re-armed after the call returns and the
   buffers go back to the hardware every 64 frames and at the end.
3. `EthFilterDprIndicateReceiveComplete(EthDB)` once per batch with any
   frame indicated.

NDIS's filter library hands each frame to the bindings whose filter wants
it and loops back sends itself (the driver does not set
`NDIS_MAC_OPTION_NO_LOOPBACK`).

**`MiniportTransferData`** (`e1k_transfer_data`): protocols that take less
than the look-ahead call `NdisTransferData` during the indication. The
receive context is `rx_cur`, the frame being indicated (pointer and
length, NULL outside an indication, which fails the call). The driver
copies from byte `offset` after the header, at most `length − 14 −
offset` bytes, into the packet's buffers (`NdisGetFirstBufferFromPacket`,
`NdisQueryBuffer`, the next-buffer link), and returns
`NDIS_STATUS_SUCCESS` synchronously
(`NDIS_MAC_OPTION_TRANSFERS_NOT_PEND`).

**Status indications**: a link change found by `e1k_link_update` (in
`MiniportHandleInterrupt` or `MiniportCheckForHang`) that differs from the
media state NDIS last had is indicated with `NdisMIndicateStatus`
(`NDIS_STATUS_MEDIA_CONNECT` or `_DISCONNECT`, no buffer) and
`NdisMIndicateStatusComplete`.

## 6. Transmit

**`MiniportSend`** (`e1k_send`), serialized, one packet: on a stopped
adapter (section 9) it fails (`NDIS_STATUS_FAILURE`), and if the
transmit ring has no free descriptor, it returns `NDIS_STATUS_RESOURCES`
(NDIS keeps the packet and sends it again after
`NdisMSendResourcesAvailable`). A packet whose
total length is under 14 or over 1514 bytes fails
(`NDIS_STATUS_FAILURE`). Otherwise its buffers are copied (`NdisMoveMemory`,
`rep movsb`) into the 2 KiB buffer of the next descriptor: the first from
`NdisGetFirstBufferFromPacket`, each with `NdisQueryBuffer`, the next by
the buffer's first field (`NdisGetNextBuffer` is not exported), at
most 64 buffers and never more bytes than the total. A total that does not
match fails the send. The packet is recorded for the descriptor, the
descriptor posted, `TDT` written, and the send returns
`NDIS_STATUS_PENDING`. The first packet of several buffers is logged
once.

**Completion** (`e1k_tx_complete`, from `MiniportHandleInterrupt` and
`MiniportCheckForHang`): each descriptor with `DD`, oldest first, completes
its packet with `NdisMSendComplete`: `NDIS_STATUS_SUCCESS`, or
`NDIS_STATUS_FAILURE` with excess or late collisions. Completion is in
the order of the sends, as a serialized miniport must. If a send was
refused for resources, `NdisMSendResourcesAvailable` follows.

## 7. OIDs

All requests complete synchronously. Query (`e1k_query`):

| OID | Answer |
| --- | --- |
| `OID_GEN_SUPPORTED_LIST` | the 34 OIDs of this table but the PnP one |
| `OID_GEN_HARDWARE_STATUS` | `NdisHardwareStatusReady` |
| `OID_GEN_MEDIA_SUPPORTED`, `_IN_USE` | `NdisMedium802_3` |
| `OID_GEN_MAXIMUM_LOOKAHEAD`, `_MAXIMUM_FRAME_SIZE` | 1500 |
| `OID_GEN_CURRENT_LOOKAHEAD` | as set (at most 1500), but frames are indicated whole anyway |
| `OID_GEN_MAXIMUM_TOTAL_SIZE`, `_TRANSMIT_BLOCK_SIZE`, `_RECEIVE_BLOCK_SIZE` | 1514 |
| `OID_GEN_LINK_SPEED` | Mbit/s × 10,000 (units of 100 bit/s). While the link is down it is the last speed seen (1000 before any), as protocols divide by it |
| `OID_GEN_TRANSMIT_BUFFER_SPACE`, `_RECEIVE_BUFFER_SPACE` | 256 × 2048 |
| `OID_GEN_VENDOR_ID` | the permanent address's first three bytes, index byte 0 |
| `OID_GEN_VENDOR_DESCRIPTION` | "W98E1KE Intel PRO/1000 (82574L, 82579) NDIS 5.0 driver" |
| `OID_GEN_VENDOR_DRIVER_VERSION` | major << 16, minor << 8, patch |
| `OID_GEN_DRIVER_VERSION` | 0x0500, two bytes |
| `OID_GEN_CURRENT_PACKET_FILTER` | as set |
| `OID_GEN_MAC_OPTIONS` | `COPY_LOOKAHEAD_DATA`, `TRANSFERS_NOT_PEND`, `RECEIVE_SERIALIZED`, and not `NO_LOOPBACK` (NDIS loops back) |
| `OID_GEN_MEDIA_CONNECT_STATUS` | the media state NDIS last had (section 2 step 11, section 5) |
| `OID_GEN_MAXIMUM_SEND_PACKETS` | 1 |
| `OID_GEN_XMIT_OK`, `_RCV_OK` | packets completed and indicated |
| `OID_GEN_XMIT_ERROR` | failed sends + `ECOL` + `LATECOL` |
| `OID_GEN_RCV_ERROR` | dropped bad descriptors + `CRCERRS`, `ALGNERRC`, `RXERRC`, `RUC`, `ROC` |
| `OID_GEN_RCV_NO_BUFFER` | `RXO` events and frames dropped with filter 0, + `MPC` |
| `OID_802_3_RCV_ERROR_ALIGNMENT`, `_XMIT_ONE_COLLISION`, `_XMIT_MORE_COLLISIONS` | `ALGNERRC`, `SCC`, `MCC` |
| `OID_802_3_PERMANENT_ADDRESS`, `_CURRENT_ADDRESS` | the NVM's, the one in use |
| `OID_802_3_MULTICAST_LIST`, `_MAXIMUM_LIST_SIZE` | the list, and 32 |
| anything else, `OID_PNP_CAPABILITIES` among them | `NDIS_STATUS_NOT_SUPPORTED` (no power management) |

Counters are 64-bit when the buffer has 8 bytes, else their low 32 bits.
A buffer too small gets `NDIS_STATUS_INVALID_LENGTH` and `BytesNeeded`.

Windows 98 has no user-mode path to a miniport's OIDs, so
`e1k_log_stats_oids` (`oid.c`, from `MiniportHalt`) queries the eight
statistics OIDs through `e1k_query` with an 8-byte and a 4-byte buffer
and logs one line starting `statistics OIDs: xmit ok N error N, rcv ok N
error N no buffer N`, with the alignment and collision counts and the
MAC's `GPTC` and `GPRC` beside them (low 32 bits). A failed query, or a
4-byte answer below the 8-byte one, makes it an `E` line. `GPTC` and
`GPRC` can lag `xmit ok` and `rcv ok` by the frames since the last
`MiniportCheckForHang` (up to 2 s) when the controller was reset before
the halt (the shutdown handler at a disable, `e1k_hw_stop` at shutdown):
the reset clears the MAC's counters before the last read.

Set (`e1k_set`):

- `OID_GEN_CURRENT_PACKET_FILTER` (4 bytes). Directed, multicast,
  all-multicast, broadcast, promiscuous and all-local are accepted, other
  bits give `NDIS_STATUS_NOT_SUPPORTED`. The filter goes into `RCTL` and
  the `MTA` through `e1k_set_filter`, and all-local needs nothing of the
  hardware.
- `OID_GEN_CURRENT_LOOKAHEAD` (4 bytes, kept up to 1500).
- `OID_GEN_PROTOCOL_OPTIONS` (4 bytes, accepted).
- `OID_802_3_MULTICAST_LIST` (a multiple of 6 bytes, at most 32
  addresses, else `NDIS_STATUS_MULTICAST_FULL`).
- Anything else: `NDIS_STATUS_NOT_SUPPORTED`.

## 8. Configuration

`NdisOpenConfiguration` on the driver key, `NdisReadConfiguration` as
`NdisParameterInteger`, `NdisReadNetworkAddress`, `NdisCloseConfiguration`
(`read_config`, `init.c`). Each keyword is passed as NT's `UNICODE_STRING`
and, if NDIS finds nothing, as an `ANSI_STRING`. A string value is parsed
as decimal in either form. The log line of each value names the form that
worked and the parameter type returned (docs/windows98-ndis.md "Strings
and configuration").

| Keyword | Values | Default | Use |
| --- | --- | --- | --- |
| `SpeedDuplex` | 0 auto, 1 10 half, 2 10 full, 3 100 half, 4 100 full, 5 1000 full | 0 | `hw->speed_duplex`: what autonegotiation advertises, 0 every mode, 1-5 that one mode, and autonegotiation stays on (core/design.md section 10, "Link modes") |
| `InterruptModeration` | 0 off, 1 low latency (50,000/s), 2 balanced (20,000/s), 3 high throughput (8,000/s) | 1 (also for a value out of range, and the INF writes "1") | `ITR` |
| `NetworkAddress` | 12 hex digits, through `NdisReadNetworkAddress` | none | the address in use, if unicast and not zero |
| `LogPackets` | 0, 1 | 0 | one `D` line per frame sent and received |
| `DebugResetAfter` | N | 0 | `MiniportCheckForHang` reports a hang at its N-th call (2 N s after initialization), once, to test `MiniportReset` |
| `DebugHoldTx` | N | 0 | from the N-th `MiniportCheckForHang` (2 N s after initialization) until the next `MiniportReset`, `MiniportSend` posts its descriptors but does not write `TDT`, so the sends stay pending. With the link up the hang check reports the hang 2 to 4 s later, and `MiniportReset` runs with sends pending (section 9). Once per initialization |
| `DebugFailReset` | N | 0 | the bring-up of the next N `MiniportReset`s fails on purpose: the controller is stopped (`e1k_hw_stop`) and the reset returns `NDIS_STATUS_HARD_ERRORS`, as when the controller does not come back. `MiniportCheckForHang`'s retries are never failed (section 9). With `DebugResetAfter` to bring the reset about |
| `ForceLink` | 0, 1 | 0 | `hw->force_link`: with `SpeedDuplex` 1-4, speed and duplex forced on MAC and PHY with autonegotiation off instead of advertised. With 0 or 5 it gives a `W` line and is ignored. On the 82579 it has given no link against an autonegotiating switch port, a known limitation (core/design.md section 10, "Link modes"). The start's `... up on ...` line ends `forced (ForceLink)` |
| `DebugMdix` | 0, 1 MDI, 2 MDI-X | 0 | the pch2 PHY's crossover (0.18) in both link modes, instead of the driver's automatic MDI/MDI-X when autonegotiating and MDI with a forced speed (`hw->mdix`, core/design.md section 10). Out of range gives a `W` line and 0 |
| `DebugLoseDpc` | N | 0 | every N-th interrupt the ISR claims, it masks the controller and sets `dpc_pending` but does not ask NDIS for `MiniportHandleInterrupt`, as if NDIS had lost it. The lost-DPC timer runs it 20 to 70 ms later (section 4) |
| `LogRing` | written by the driver | | the log ring's linear address, a `REG_DWORD` (`NdisParameterHexInteger`), for `E1KLOG.EXE` (section 13) |
| `PmBoot` | written by the driver | | the breadcrumbs' boot number, read, plus one, and written back as a string (section 13), since Windows 98 SE's `NdisReadConfiguration` reads a `REG_DWORD` back as 0 |

The first three are Advanced properties of the INF
(docs/windows98-ndis.md "The INF").
The next seven are hidden switches, set by hand in the driver key
(`REGEDIT /s` of a `.REG` file and a restart, with `ForceLink` for a partner
that does not autonegotiate and the others for debugging), never written by
the INF or the driver. 0 or absent leaves the driver as without them.
`MiniportInitialize` logs each value it finds (an `I` line `registry
NAME = N`) and, when any hidden switch is non-zero, one `W` line
`hidden registry switches set: ...` naming them. A switch left set costs
what its row says at every start: `LogPackets` a log line per frame,
`DebugResetAfter` a reset and `DebugHoldTx` a stalled transmit and a
reset (a few seconds without traffic), `DebugFailReset` failed resets
when one happens, `DebugLoseDpc` 20 to 70 ms of delay at every N-th
interrupt, and `ForceLink` and `DebugMdix` change the link set-up. The driver
writes `LogRing` and `PmBoot` at every `MiniportInitialize` with
`NdisWriteConfiguration`. A value left from an earlier boot is
harmless (`E1KLOG.EXE` checks the address, section 13).

## 9. Reset and the hang check

**`MiniportCheckForHang`** (`e1k_check_for_hang`, every 2 s). After a
failed reset (stopped 1, below) it tries the bring-up once more, and on
a stopped adapter it does nothing (`FALSE`). Otherwise, in order:

1. The statistics are summed.
2. A lost `MiniportHandleInterrupt` is run (section 4).
3. The breadcrumbs' anomalies are logged (section 13).
4. `e1k_link_update` and a status indication on a change (QEMU raises no
   `LSC` when the link drops for autonegotiation).
5. A link down at 3 and at 30 calls in a row (6 s, 60 s) logs
   `e1k_hw_link_diag`'s line (MAC and PHY state, also logged when the
   link wait of `MiniportInitialize` ends without a link).
6. Finished sends are completed (a lost `TXDW`).
7. `RDT` is written again even if no descriptor was done (a lost tail
   write would otherwise stall receive for good).
8. `DebugHoldTx` and `DebugResetAfter` (section 8).
9. `TRUE` when core/ has seen a tail write read back wrong
   (`hw.tail_error`, the 82579's register arbiter, core/design.md
   section 10).
10. The hang test: `TRUE` when sends are pending, were already pending
    at the previous call, none completed in between and the link is up,
    i.e. a descriptor not written back for 2 s with the link up.

"None completed" is `tx_done`, a count of completed descriptors that
only grows, unchanged:
a ring index such as `next_to_clean` would also be unchanged after
exactly one turn of the ring, which under steady transmit happens by
chance about once in 256 checks and would reset the adapter for
nothing.

**`MiniportReset`** (`e1k_reset`, at `DISPATCH_LEVEL`): interrupts go
off. The packets of pending sends are forgotten, never completed: NDIS
completes the sends a serialized miniport has pended itself, after
`MiniportReset`, and an `NdisMSendComplete` for one of them after the
reset faults inside NDIS (docs/windows98-ndis.md "Reset"). A
`DebugHoldTx` hold ends. Then comes the bring-up of section 2 step 9
without reading the address again (the address, filter and multicast
list are kept, so `AddressingReset` is FALSE), and interrupts go on and
`LSC` is raised. A failed bring-up returns `NDIS_STATUS_HARD_ERRORS`
(`DebugFailReset`, section 8, makes one on purpose).

**Stopped.** `stopped` is 2 after the shutdown handler and 1 after a
failed bring-up in `MiniportReset`, 0 again after a good one. A stopped
adapter turns interrupts on nowhere (`e1k_irq_on`), fails sends, skips the
hang check, leaves `RCTL` alone when NDIS sets a packet filter (a
receive enable after the global reset would receive into address 0), and
a `MiniportHandleInterrupt` queued before the stop does nothing. After
the shutdown handler `MiniportReset` does nothing either and returns
`NDIS_STATUS_HARD_ERRORS`, while after a failed reset the next one tries
again. NDIS does not ask for one by itself after a failed reset, so
`MiniportCheckForHang` retries the bring-up at each call (every 2 s) while
the adapter is stopped by a failed reset, never after the shutdown
handler (stopped 2 is final): `W` lines `CheckForHang: bring-up retry N
after a failed reset` (the first ten, then every 64th), the result of a
failed one (the first ten), and on success `the controller is back after
N retries`. Then the adapter is no longer stopped, interrupts are on and
`LSC` raised, so the link is read and indicated again. The breadcrumbs
count the retries and the good ones. `DebugResetAfter` 10 with
`DebugFailReset` 1 exercises the path: the reset fails on purpose, the
first `MiniportCheckForHang` 2 s later brings the controller back, and
the link is indicated down and up. `MiniportHalt` masks and stops the
controller in every case (section 2).

## 10. The NDIS header

`ndis5.h` replaces MinGW's `ddk/ndis.h` (toolchain.md section 2). Its
rules:

- Every NDIS call is declared as the `__declspec(dllimport) __stdcall`
  function `NDIS.SYS` exports. A call the NT DDK makes a macro is either
  an exported function of the same name, a macro for another exported
  function (`NdisMInitializeWrapper`, `NdisMSetTimer`), or replaced by
  the driver's own code (memory, I/O, delays, `NdisGetNextBuffer`). The
  table is docs/windows98-ndis.md "Calls and structures", and the import
  audit holds every import to Windows 98 SE's export list.
- Constants and layouts are copied from MinGW's header and compared with
  it by `tests/xcheck.py` on every `make test`. A new constant or
  structure is added with a line in the xcheck's tables when its name
  pattern is not already covered.
- Structures NDIS fills and the driver never reads
  (`NDIS_MINIPORT_INTERRUPT`, `NDIS_MINIPORT_TIMER`) are 256 bytes of
  opaque, 8-aligned storage, at least NT's size.
- The only structure fields the driver depends on by offset are the three of
  `NDIS_MINIPORT_BLOCK` (`E1K_MB_*`, read with `e1k_mb_field`) and
  `NDIS_BUFFER.Next`. Beside them the breadcrumbs read, never write,
  Windows 98 SE `NDIS.VXD` internals at the offsets of
  docs/windows98-ndis.md "The miniport lock, the DPC and timers"
  (`E1K_NB_*` in the block, `E1K_NI_*` in the driver's own
  `NDIS_MINIPORT_INTERRUPT`, `E1K_NT_*` in its `NDIS_MINIPORT_TIMER`,
  all in `adapter.h`), through `e1k_nb_rd32`, which reads nothing when the
  handle is outside the system arena. Nothing the driver does depends on
  the values.

## 11. I/O without the HAL

The NT DDK's port and register macros call the HAL, which a Windows 98
miniport cannot import (direction 2). The driver runs in ring 0, where
`in`, `out` and memory accesses need no help: `io.h` has `e1k_inb`,
`e1k_outb`, `e1k_mmio_rd32`, `e1k_mmio_wr32` (one 32-bit `mov` each,
with a compiler memory barrier), `e1k_mmio_rd16`, `e1k_mmio_wr16` (a
16-bit `movw`, for the PCH's flash registers), `e1k_rdtsc` and
`e1k_cpu_pause`. BAR0 and BAR1 are mapped with `NdisMMapIoSpace`, which
is exported.

## 12. Delays

`NdisStallExecution` is a macro for the kernel's
`KeStallExecutionProcessor`, which Windows 98 SE does not provide to
miniports, so the driver busy-waits on the time stamp counter:
`delay_us(us)` spins with `pause` until `us × ticks-per-µs` TSC ticks have
passed (64-bit arithmetic without division, so no libgcc call). The
target CPUs (Sandy Bridge, Ivy Bridge) have an invariant TSC.

`delay_init`, called once from `DriverEntry`, calibrates: PIT channel 2
in mode 0 counts 5,965 clocks of 1.193182 MHz (5.000 ms) with the
speaker off, OUT2 is polled in port 0x61 bit 5, and the TSC ticks across
are divided by the microseconds. Interrupts during the measurement can
only add ticks, so every error lengthens delays. If OUT2 does not rise
within 400 million TSC ticks, or the result is outside 100 to 10,000
ticks per µs, the driver logs a warning and assumes 4,000 ticks per µs
(a 4 GHz TSC), which again only lengthens delays. Port 0x61 bits 0 and 1
are restored afterwards. Port 0x61's refresh toggle (bit 4) is not used:
QEMU's PC speaker model flips it on every read
(`hw/audio/pcspk.c`, its `dummy_refresh_clock`) rather than with time.

`delay_us` records the wait in progress (its length and start) in the
breadcrumbs (section 13), so a CPU that hangs in a wait shows it.

`NdisMSleep` (exported) is for waits of milliseconds where the caller
may sleep (the link wait of `MiniportInitialize`), and `delay_us` is for the
short waits of hardware sequences (direction 7: each wait still has its
own timeout).

## 13. Log

`log_line(level, fmt, ...)` and `log_vline` format with `core/fmt.c` into
a line of at most 159 characters, `e1k [L] text\n`, copy it into the ring
`e1k_log_ring` (with the text's fingerprints in the breadcrumbs, below)
and, when enabled, write it to I/O port 0xE9.

**The ring** (`struct log_ring`, `log.h`) is in the image's `.data`:
`sig` (8 bytes, `E1KLOG` and two zeros), `head` (32 bits, the running
count of bytes ever written, and the next byte goes to `head` mod `size`),
`size` (32 bits, 65,536), then `size` bytes of text, the oldest
overwritten first. A line's text is copied in before `head` moves past
it. This layout is the contract with the dump tool.

`log_init` writes the signature and enables port 0xE9 only if two reads
of the port return 0xE9: QEMU's `isa-debugcon` answers reads with its
read-back value 0xE9, while on a PC the port is unassigned, a read goes
to the LPC bus and returns 0xFF, and nothing is ever written there. On
real hardware the ring is the log.

**How the dump tool finds the ring.** `MiniportInitialize` writes the
ring's linear address into the driver key as `LogRing`
(`NdisWriteConfiguration`, an `NdisParameterHexInteger`, which Windows 98
SE stores as a `REG_DWORD`) and logs `log ring at ADDRESS (65536 bytes)
published as LogRing`. A failed write is a `W` line with the address,
for `E1KLOG /addr`. NDIS loads the driver into the system arena
(0xC0000000 and up, for example image at 0xC29C1FA0 and ring at
0xC29CA9E0), which Windows 98 maps readable for
Win32 programs too, so `E1KLOG.EXE` (tools/README.md) reads the ring
directly: it takes the first `LogRing` under
`HKLM\System\CurrentControlSet\Services\Class\Net` whose address is
readable (`IsBadReadPtr`) over the header and the text and holds the
signature and size 65,536. A value left from an earlier boot that points
at anything else is reported and skipped. It copies the text, reads
`head` again and drops what the driver may have overwritten meanwhile
(the bytes the head moved over, plus one line), and starts at a line
boundary. Other ways were weighed: a scan of the system arena for the
signature (slow, and it can find stale copies), an OID or a VxD service
(no user-mode path to a miniport on Windows 98, and a VxD would break
direction 2). The value costs one NDIS export that Windows 98 SE has, and
no import outside `NDIS.SYS`. In QEMU the dump equals the port 0xE9 log
byte for byte (after CR LF to LF), also after the ring has wrapped, and
a `/follow` run is a gapless copy of it.

`log_line` is not reentrant. The ISR does not log (direction 8), and the
other callers are serialized by NDIS. Per-frame lines only with
`LogPackets` (section 8).

### Breadcrumbs

A hang that takes the whole PC down leaves no log to fetch: the ring is
in memory, and any remote agent is gone with Windows. So the driver
keeps, beside the ring, a block of state that survives a press of the
reset button in RAM, and `E1KPM.EXE` (tools/README.md) finds it from DOS
afterwards (docs/testing.md "After a hang"). `E1KLOG /c` shows the same
block while Windows runs.

**Layout** (`crumbs.h`, the contract of the driver, `E1KLOG.EXE` and
`E1KPM.EXE`, in 32-bit words only, layout 3). The ring and the block are one
static object, `struct log_area` (`log.h`): the ring, then 4,112 bytes in
which `log_init` places the block (1,848 bytes) 16-byte aligned and
within one page, so that it is one piece of physical memory. It holds:

- the header: a 16-byte signature (`E1K!` `CRUM` `BS\0\1` and the build
  id, an FNV-1a of the version and build label), the layout, the size,
  its own linear address and the ring's and the text's, the TSC rate, the
  TSC at `log_init`, the boot number and a checksum of these. The
  signature is written at run time as four stores and is never one run
  of bytes in the image or the tools, so a copy of a file in a disk cache
  is not taken for a block.
- the places: where the serialized handlers are (`where_main`) and where
  the ISR is (`where_isr`), each with its TSC. Also the `delay_us` in
  progress and its start, the nesting depth, the last register the main
  context and the ISR touched (`os_rd32`/`os_wr32` store it before the
  access, so a CPU stuck on a register access leaves its name), the
  ring's head, which contexts ran with the interrupt flag on or off, and
  the PIC masks seen in the ISR, `NdisMSynchronizeWithInterrupt` and
  `MiniportHandleInterrupt`.
- the stack: `ESP` at the latest serialized handler's entry and the
  lowest seen there (`esp_at_where`, `esp_min_main`), at the outermost
  running handler's entry (`esp_outer`), the most bytes below that seen
  at a place, a log line or a `delay_us` (`esp_used_max`), and `ESP` at
  the latest ISR entry and its lowest (`esp_isr`, `esp_min_isr`).
  Windows 98 runs the handlers and the ISR on different ring-0 stacks
  (in QEMU about 0xD58D9D2C and 0xD581AAD4, and during
  `MiniportInitialize` about 0xC26A2Axx). The deepest the driver goes
  below a handler's entry is about 600 bytes.
- counters: ISR calls, claimed, called while masked (and the longest run
  of those), not ours, `ICR` all ones, the `IMS` checks and claims of
  section 4, `MiniportHandleInterrupt` runs (also on a stopped adapter,
  and lost ones), sends, `NDIS_STATUS_RESOURCES`, failed sends,
  completions, `NdisMSendResourcesAvailable`, receive descriptors, frames
  indicated, indication batches, bad frames, `RXO`, `TransferData` calls
  and bytes, link updates and changes, status indications,
  `CheckForHang` calls, hangs reported, resets and failed ones, the
  bring-up retries after a failed reset and the good ones,
  interrupts on and off, nested handlers and unexpected nestings (a
  serialized handler inside another one that NDIS should not nest, e.g.
  `CheckForHang` inside `MiniportHandleInterrupt`), log lines.
- snapshots: `RDH`, `RDT`, `TDH`, `TDT` (every 32nd
  `MiniportHandleInterrupt` and every `CheckForHang`), the rings' software
  positions, the last `TDT` written, `irq_enabled` (stored wherever the
  driver sets it), the stopped state,
  link and media. Also the time of the last ISR claim,
  `MiniportHandleInterrupt`, `CheckForHang`, send and receive batch.
- the lost-DPC timer (section 4): callbacks, idle ones, and the intervals
  between callbacks measured by the TSC. For the intervals it keeps the
  count, minimum, maximum and when it ended, their sum in microseconds
  as two words (64 bits, so that the mean stays right past 71.6 minutes
  of uptime, where 32 bits wrap), and those over twice the period, each
  also an entry in the history. The mean is divided with 32-bit
  operations only (`cr_mean`, no 64-bit division in the driver or in
  16-bit DOS). Then the NDIS lock dword and holder tag seen inside it,
  the `MiniportHandleInterrupt`s it ran, and when the ISR last set
  `dpc_pending`.
- the holder tag NDIS left in the block when each `MiniportHandleInterrupt`
  ran: `ndisMDpc` (straight from the DPC),
  `ndisMDpcTimer` (a DPC deferred because the lock was busy), or another
  (counted, the last one kept).
- NDIS's state at the latest lost `MiniportHandleInterrupt`, taken once
  per wait by whichever of the timer and `CheckForHang` finds it: the
  number of such records, who found it, when, how long after the ISR
  queued it, the ISR call count and the causes pending. Then the block's flags
  (+3Ch), lock dword (+2Ch), holder tag (+394h), the heads of its deferred
  DPC and timer work queues (+19Ch, +1BCh), its interrupt pointer (+38h)
  and whether that is the driver's, and that interrupt's DPC: the
  inserted byte, `DpcCount` and the VMM event handle
  (docs/windows98-ndis.md "The miniport lock, the DPC and timers").
- the last 16 `ICR` values claimed with their TSC and ISR call number,
  and the last 32 handler entries and exits and rarer steps (status
  indications, `NdisMSendResourcesAvailable`, the link update, core/'s
  reset) with their TSC and depth.
- the ring's pieces: the text spans 16 or 17 pages, which Windows 98 maps
  onto physical pages in any order. For each page-sized piece: its offset
  in the text and in its page, whether it was written, its first four
  bytes, and two sums over its bytes, Σ (byte + 1) × m(offset in the
  page) modulo 2^32 with two sets of odd multipliers (`cr_ma`, `cr_mb`).
  `log_vline` updates them byte by byte as it writes (one multiply
  each), and `E1KPM.EXE` takes a physical page whose bytes give the same
  sums for that piece.

**Stores and cost.** Plain stores, no locks: the ISR writes only its own
fields and counters, everything else runs serialized by NDIS. A place is
two stores and an `rdtsc`. Per frame there are two (before and after the
indication) and per send two. `PmBoot` in the driver key, read and
written back plus one by `MiniportInitialize` (section 8), numbers the
boots, so that `E1KPM.EXE` picks the newest block when RAM still holds
blocks of earlier boots. `log_init` sets the rest of the header.

**Flushes.** A reset discards the CPU's caches without writing them back,
and the block's lines, written thousands of times a second, would
otherwise stay in the cache and reach RAM rarely. When `CPUID` reports
`CLFLUSH`, the driver writes them back with `clflush`: the places at
every `MiniportHandleInterrupt` and every 64th frame indicated, the hot
part (places, counters, snapshots) at every 16th `MiniportHandleInterrupt`,
every 16th claimed interrupt, every 64th send and every 4,096th call
while masked, the whole block at every `CheckForHang`, reset,
initialization, halt and shutdown, and each log line's text, pieces and
head as it is written. `clflush` writes a cache line back and drops it. It
touches no FPU, MMX or SSE state, which is what direction 2 guards
(Windows 98 does not save that state for kernel code). QEMU has
no cache to lose and its CPU model no `CLFLUSH`. The `I` line `breadcrumbs
at ADDRESS, boot N, clflush on|off` says which applies.

**The test in QEMU**: with traffic running, `vmctl.py hmp system_reset`
(QEMU keeps RAM), "Command prompt only", `E1KPM.EXE`. The block is found
and the ring's text equals the boot's port 0xE9 log byte for byte, also
with all 17 pieces written (`LogPackets`), and the counters and places
are those of the handler that was running.

## 14. The OS interface of core/

`os_ndis.c` implements `core/os.h`: `os_rd32`/`os_wr32` on the mapped
BAR0 (`hw->bar0`), each storing the register in the breadcrumbs first
(section 13), `os_flash_rd16`/`wr16`/`rd32`/`wr32` on the mapped
BAR1 (`hw->bar1`, pch2 only, with the 16-bit `movw` from `io.h` for `HSFSTS` and
`HSFCTL`), `os_pci_read`/`os_pci_write` = `NdisReadPciSlotInformation`/
`NdisWritePciSlotInformation` with the adapter handle, slot 0 (called
from `MiniportInitialize` only), `os_udelay` = `delay_us`, `os_msleep` busy-waits in
steps of at most 500 ms (core/ runs from `MiniportReset` at
`DISPATCH_LEVEL` and from the shutdown handler, where `NdisMSleep` is
not allowed), `os_log` = `log_vline`.

## 15. Rules for code in this folder

- Imports only through `ndis5.h`, nothing from MinGW's DDK headers, no C
  library headers except `<stdarg.h>` and `<stddef.h>`.
- Every file-scope and static variable has an initialiser (no `.bss`,
  toolchain.md section 5).
- No floating point, and nothing gcc would turn into SSE
  (`-mgeneral-regs-only` enforces it).
- Stack frames stay well under 1 KiB (`-Wframe-larger-than=1024`).
