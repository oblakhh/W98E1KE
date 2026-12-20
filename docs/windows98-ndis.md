# Windows 98 SE's NDIS

What Windows 98 SE's NDIS (`NDIS.VXD` 4.10.2222) provides to an NDIS 5.0
`.SYS` miniport and where it differs from the NT DDK that MinGW's
headers follow: the functions it exports, how the driver calls each NDIS
interface it uses, the offsets it relies on, the miniport lock and the
way a `MiniportHandleInterrupt` gets lost, reset, DMA memory, how
Windows places a PCI device's resources, and what an INF for such a
miniport contains. These are the facts behind design direction 11
([design.md](design.md)) and the import audit. The driver's own
contracts are in [ndis/design.md](../ndis/design.md), the toolchain in
[toolchain.md](toolchain.md).

Status words: **checked** means the driver compares the fact with the
running system at every `MiniportInitialize`, **verified** means
observed on Windows 98 SE, **from the code** means read from the
`NDIS.VXD` disassembly only, **inferred** means concluded from
behaviour.

Contents: Exports, Calls and structures, The miniport block, Strings and
configuration, The miniport lock, the DPC and timers, Reset, DMA memory,
Resources, The INF, Sources.

## Exports

On Windows 98 SE the `NDIS.SYS` interface is provided by `NDIS.VXD`: the
imports of a miniport's PE image from `NDIS.SYS` are resolved by name
against a table of names inside `NDIS.VXD` (inferred from the table,
whose content is exactly NDIS's miniport and protocol functions, and
verified when the driver loads). An import whose name is not in the
table cannot be resolved.

`NDIS.VXD` of Windows 98 SE is version 4.10.2222 (166,053 bytes). Its
name table lies between file offsets 0x258E0 (`NdisVersion`) and 0x28080
(`NdisCoAssignInstanceName` at 0x28068), visible with

    strings -t x NDIS.VXD

The table's names are interleaved with registry value names the VxD
uses (`NetworkAddress`, `PnPCapabilities`, `BusType`, `DeviceVxDs`,
`SlotNumber`, ...). Those are not functions and are left out. What
remains are 278 names: the NDIS functions (`Ndis*`, `NdisM*`, `NdisCo*`,
`NdisCl*`, `NdisCm*`, `NdisIM*`), the filter libraries (`Eth*`, `Tr*`,
`Fddi*`, `Arc*`) and `NDIS_BUFFER_TO_SPAN_PAGES`. After the table,
`IPAddInterface` and its neighbours (0x28084 on) belong to the VxD's
TCP/IP interface, and the string `Translation` at 0x28895 to the version
resource. Neither is an export.

The list the import audit uses is `tools/gen/exports/win98se/ndis.txt`:
one name per line, sorted case-insensitively (`LC_ALL=C sort -f`), with
a comment header. `tools/gen/check_imports.py` strips the stdcall
decoration (`_Name@N`) of an import before looking it up, and `make
test` fails on an import that is not in the list.

Absent from the table: `NdisMIndicateReceivePacket` (a macro through the
block on NT, so the driver's receive path is copy-based with the filter
library's indication), `NdisInitializeString`, and the NDIS 5.1
functions (`NdisMRegisterUnloadHandler`, `NdisMGetDmaAlignment`,
`NdisGetPacketCancelId`).

## Calls and structures

Every NDIS call `ndis/ndis5.h` declares for the driver. "NT" is
MinGW-w64's `ddk/ndis.h`, "98 SE" is presence in the export list. Every
call the driver makes is a function import.

| Call | NT | 98 SE | The driver |
| --- | --- | --- | --- |
| `NdisMInitializeWrapper` | macro for `NdisInitializeWrapper` | no (`NdisInitializeWrapper` yes) | `NdisInitializeWrapper` |
| `NdisTerminateWrapper` | function | yes | function |
| `NdisMRegisterMiniport` | function | yes | function, NDIS 5.0 characteristics (96 bytes) |
| `NdisMSetAttributesEx` | function | yes | function |
| `NdisMRegisterAdapterShutdownHandler`, `NdisMDeregisterAdapterShutdownHandler` | function | yes | function |
| `NdisAllocateMemory`, `NdisAllocateMemoryWithTag`, `NdisFreeMemory` | function | yes | function |
| `NdisMAllocateSharedMemory`, `NdisMFreeSharedMemory` | function | yes | function ("DMA memory") |
| `NdisMAllocateMapRegisters`, `NdisMFreeMapRegisters` | function | yes | function, only if shared memory fails without |
| `NdisMQueryAdapterResources` | function | yes | function |
| `NdisReadPciSlotInformation`, `NdisWritePciSlotInformation` | function | yes | function |
| `NdisMMapIoSpace`, `NdisMUnmapIoSpace` | function | yes | function |
| `NdisMRegisterInterrupt`, `NdisMDeregisterInterrupt`, `NdisMSynchronizeWithInterrupt` | function | yes | function |
| `NdisMInitializeTimer`, `NdisMSetPeriodicTimer`, `NdisMCancelTimer` | function | yes | function (the lost-DPC timer) |
| `NdisMSetTimer` | macro for `NdisSetTimer` | no (`NdisSetTimer` yes) | `NdisSetTimer` with the miniport timer, as the NT macro does |
| `NdisMSleep`, `NdisGetCurrentSystemTime`, `NdisGetSystemUpTime` | function | yes | function |
| `NdisStallExecution` | macro for `KeStallExecutionProcessor` (ntoskrnl) | no | own TSC delay, `delay_us` (ndis/design.md "Delays") |
| `NdisOpenConfiguration`, `NdisReadConfiguration`, `NdisCloseConfiguration`, `NdisReadNetworkAddress` | function | yes | function, keywords as Unicode `NDIS_STRING` |
| `NdisWriteConfiguration` | function | yes | function |
| `NdisWriteErrorLogEntry` | function, `__cdecl`, variadic | yes | function, through its import slot (toolchain.md section 2) |
| `NdisQueryBuffer`, `NdisQueryBufferOffset`, `NdisBufferLength`, `NdisBufferVirtualAddress` | macros over the MDL | yes | function |
| `NdisGetFirstBufferFromPacket` | macro over the packet and MDL | yes | function |
| `NdisQueryPacket` | macro over the packet's private part | no | `NdisGetFirstBufferFromPacket` |
| `NdisGetNextBuffer` | macro: `MDL.Next` | no | reads `NDIS_BUFFER.Next` (offset 0) |
| `NdisMSendComplete`, `NdisMSendResourcesAvailable`, `NdisMTransferDataComplete`, `NdisMResetComplete`, `NdisMQueryInformationComplete`, `NdisMSetInformationComplete` | macros through `NDIS_MINIPORT_BLOCK` handlers | yes | function |
| `NdisMIndicateStatus`, `NdisMIndicateStatusComplete` | macros through the block | yes | function |
| `NdisMEthIndicateReceive`, `NdisMEthIndicateReceiveComplete` | macros: `Block->EthRxIndicateHandler(Block->EthDB, ...)`, `Block->EthRxCompleteHandler(Block->EthDB)` | no | `EthFilterDprIndicateReceive(EthDB, ...)`, `EthFilterDprIndicateReceiveComplete(EthDB)`, both exported, with `EthDB` read from the block |
| `NdisMoveMemory`, `NdisZeroMemory` | macros for `RtlCopyMemory`, `RtlZeroMemory` (ntoskrnl) | no | `memcpy`, `memset` (`ndis/crt.c`) |
| `NdisRawReadPort*`, `NdisRawWritePort*`, `NdisReadRegister*`, `NdisWriteRegister*` | macros for the HAL's `READ_PORT_*`, `READ_REGISTER_*` | no | inline `in`, `out`, `mov` (`ndis/io.h`) |

The driver imports 38 functions (`check_imports.py --list`). Declared in
`ndis5.h` but not imported, because every request completes
synchronously: `NdisAllocateMemoryWithTag`, `NdisQueryBufferOffset`,
`NdisMTransferDataComplete`, `NdisMResetComplete`,
`NdisMQueryInformationComplete`, `NdisMSetInformationComplete`,
`NdisSetTimer` and the time functions other than `NdisMSleep`.

Structures:

| Structure | Use | Layout in `ndis5.h` | Source |
| --- | --- | --- | --- |
| `NDIS_MINIPORT_CHARACTERISTICS` | passed to `NdisMRegisterMiniport` | NDIS 5.0: the 3.0 handlers, the three of 4.0, six connection-oriented pointers left NULL. 96 bytes, `Reserved` at 4, `SendHandler` at 0x30, `SendPacketsHandler` at 0x40 | MinGW `NDIS50_MINIPORT_CHARACTERISTICS`, xcheck |
| `CM_PARTIAL_RESOURCE_DESCRIPTOR`, `CM_PARTIAL_RESOURCE_LIST` (`NDIS_RESOURCE_LIST`) | `NdisMQueryAdapterResources` output | packed to 4: descriptor 16 bytes, `u` at 4 (`Start` at 4, `Length` at 12), the list's `Count` at 4, descriptors at 8 | MinGW `wdm.h`, xcheck |
| `NDIS_CONFIGURATION_PARAMETER` | `NdisReadConfiguration` output | 12 bytes, data at 4 | MinGW, xcheck |
| `NDIS_STRING` (`UNICODE_STRING`) | configuration keywords, the registry path | 8 bytes: lengths in bytes, UTF-16 buffer at 4 | MinGW, xcheck |
| `ANSI_STRING` | the keyword's second form, never needed | 8 bytes, buffer at 4 | MinGW, xcheck |
| `NDIS_PHYSICAL_ADDRESS` (`LARGE_INTEGER`) | memory and DMA addresses, passed by value | 8 bytes | MinGW, xcheck |
| `NDIS_MINIPORT_INTERRUPT`, `NDIS_MINIPORT_TIMER` | storage the driver allocates and NDIS fills | opaque, 256 bytes, 8-aligned. NT's are 80 and 88 bytes, Windows 98 SE uses 80 and 84 | sizes from MinGW, xcheck checks ours is not smaller |
| `NDIS_PACKET` | send and transfer-data handlers | opaque, reached only through exported functions | |
| `NDIS_BUFFER` | the buffers of a packet | only `Next` at offset 0 | MinGW `MDL`, xcheck |
| `NDIS_MINIPORT_BLOCK` | the adapter handle | three fields read by offset ("The miniport block") | MinGW, xcheck |

**`NDIS_BUFFER.Next`.** `NdisGetNextBuffer` is a macro on NT (`*Next =
Buffer->Next`, `NDIS_BUFFER` being the `MDL`) and is not exported on
Windows 98 SE, so the driver reads the first field of the buffer itself.
On Windows 98 SE the next-buffer link is the first field too (verified):
TCP/IP's first send at every start is a packet of 4 buffers and 342
bytes (the DHCP request), and every multi-buffer send walked by that
field with `NdisQueryBuffer` on each adds up to the total
`NdisGetFirstBufferFromPacket` reports.

## The miniport block

The adapter handle NDIS passes to `MiniportInitialize` is a pointer to
NDIS's `NDIS_MINIPORT_BLOCK`. Receive indication needs three of its
fields, because the NT macros `NdisMEthIndicateReceive` and
`NdisMEthIndicateReceiveComplete` have no exported function on Windows
98 SE while the filter functions their handlers point to on NT are
exported:

| Field | NT NDIS 5.0 offset | `ndis5.h` |
| --- | --- | --- |
| `EthDB` (the Ethernet filter database) | 0x0D8 | `E1K_MB_ETH_DB` |
| `EthRxIndicateHandler` | 0x164 | `E1K_MB_ETH_RX_INDICATE` |
| `EthRxCompleteHandler` | 0x170 | `E1K_MB_ETH_RX_COMPLETE` |

The offsets are those of MinGW's `struct _NDIS_MINIPORT_BLOCK` for i386
(`NDIS_TIMER` 72 bytes, `KSPIN_LOCK` 4), compared on every `make test`
by `ndis/tests/xcheck.py`. Windows 98 SE's `NDIS.VXD` lays these three
fields out at the same offsets (checked): before the first indication of
each batch the driver requires `EthRxIndicateHandler` to be the address
of the imported `EthFilterDprIndicateReceive`, `EthRxCompleteHandler`
that of `EthFilterDprIndicateReceiveComplete`, and `EthDB` to be
non-null. The values are already there during `MiniportInitialize`.
`EthDB` is a new pointer at each initialization and is read again for
every frame, because NDIS may recreate the filter.

The breadcrumbs also read, and never write, `NDIS.VXD` internals of the
block, of the driver's `NDIS_MINIPORT_INTERRUPT` and of its
`NDIS_MINIPORT_TIMER`. Those offsets are in "The miniport lock, the DPC
and timers" below. Nothing the driver does depends on their values.

## Strings and configuration

NT's `NDIS_STRING` is a `UNICODE_STRING`, while Windows 95's NDIS 3 DDK
made it an ANSI `STRING`. For an NDIS 5.0 `.SYS` miniport, Windows 98
SE's `NdisReadConfiguration` takes the keyword as `UNICODE_STRING`
(UTF-16, lengths in bytes, verified). The driver still tries the ANSI
form after a failure, but it has never been the one that worked.

- A registry string value asked for as `NdisParameterInteger` comes back
  as type 0 (`NdisParameterInteger`), converted from decimal:
  `SpeedDuplex` "0" reads as 0.
- A keyword that is not in the driver key fails with
  `NDIS_STATUS_FAILURE` (0xC0000001) in either form.
- `NdisWriteConfiguration` with an `NdisParameterHexInteger` writes a
  `REG_DWORD` into the driver key (`"LogRing"=dword:c29ca9e0` in a
  `REGEDIT /e` export). One written as `NdisParameterInteger` is a
  `REG_DWORD` too.
- Such a `REG_DWORD` does not read back: `NdisReadConfiguration` asked
  for `NdisParameterInteger` returns success, type 0 and the value 0.
- A value meant to be read back is written as `NdisParameterString` (a
  Unicode string of decimal digits), which reads back as type 0 with its
  value. The driver's `PmBoot` is written that way.

## The miniport lock, the DPC and timers

How `NDIS.VXD` runs a serialized miniport's `MiniportHandleInterrupt`
and its timers under the miniport lock, and where either can be deferred
or dropped. What the driver does about it is ndis/design.md section 4
("A lost `MiniportHandleInterrupt`") and section 13. The offsets are
`E1K_NB_*`, `E1K_NI_*` and `E1K_NT_*` in `ndis/adapter.h`.

All of this is from the code: `NDIS.VXD` disassembled per LE object.
Object 1 holds the run-time code and object 4 the initialization code,
and addresses below are offsets in those objects. The NT names
(`ndisMIsr`, `ndisMDpc`, `ndisMDpcTimer`, `ndisMTimerDpc`) are given to
the functions by what they do, because the VxD has no symbols. The
offsets marked "checked" are compared by the driver at every
`MiniportInitialize` (the `I` line `NDIS layout: ...`).

### The contexts

Read by the driver in each context from `pushfl` and the 8259s' mask
registers (verified in QEMU and on the Q77 board):

| Context | CPU interrupt flag | The adapter's IRQ at the 8259 |
| --- | --- | --- |
| `MiniportISR` | off | masked |
| the function given to `NdisMSynchronizeWithInterrupt` | on | masked |
| `MiniportHandleInterrupt` | on | unmasked |
| `MiniportCheckForHang`, `MiniportSend`, a miniport timer | on | not read |

So `NdisMSynchronizeWithInterrupt` excludes the miniport's ISR by
masking its IRQ line at the PIC, not by disabling interrupts: other
IRQs, and the ISR of another driver on another line, still run during
the function, but the ISRs sharing the same line do not.
`MiniportHandleInterrupt` runs with its line unmasked, so the ISR can
run during it for another device on the line.

### The lock

A byte of `NDIS_MINIPORT_BLOCK` at +2Dh is the serialized miniport's
lock: 1 while NDIS runs one of the miniport's handlers, 0 otherwise. The
code that takes it also stores a tag at +394h saying who holds it, and
clears it with the lock: 000A0339h `ndisMDpc` (object 1 +4E8Ch),
000A03A4h `ndisMDpcTimer` (+4FACh), 000A0057h `ndisMTimerDpc` (+4A73h).
After the handler, the holder runs the deferred work (`call
[block+118h]`, or object 1 +3FB0h when +1A8h is set), then releases the
lock. If the byte at +2Ch is 1 it is cleared and object 1 +28AAh called
with the lock's address (a waiter woken, inferred).

Work that finds the lock taken is queued on the block by type: a free
list at +1C8h + 4 × type and a singly linked queue whose head is at
+19Ch + 4 × type (object 1 +3E90h for DPCs, +3F10h for timers, which
allocates the entry). A queued entry is run only by the deferred
processing of whoever holds the lock next, and, when the block's flags
(+3Ch) have bit 8000h and neither 20000h nor 40000h, by a 15 ms timer at
+330h armed at the queuing. The flags read 0041000Ah during
`MiniportInitialize` and 00412008h while the adapter runs (verified in
QEMU and on the Q77 board): bit 8000h is clear, so for this miniport a
deferred DPC has no 15 ms retry and waits for the next lock holder.

### From the ISR to MiniportHandleInterrupt

`NdisMRegisterInterrupt` (object 4 +11230h) zeroes the
`NDIS_MINIPORT_INTERRUPT` the miniport provides (80 bytes), stores it in
the block at +38h and the block in it at +34h (checked), the
`MiniportISR` at +0Ch, `MiniportHandleInterrupt` at +10h (from the
block's +150h), clears `DpcCount` (+38h), sets up the DPC at +14h with
`ndisMDpc` as its routine and the interrupt as its context, and clears
flag 20h of the block (set again on the deregistration path).

**`ndisMIsr`** (object 1 +4D60h), from VPICD: when the block's flags
have bit 80000000h the miniport's ISR is not called, otherwise it calls
`MiniportISR(&recognized, &queue, context)`. With `queue` set it
increments `DpcCount` and inserts the DPC (object 1 +4830h): if the byte
at DPC +2 (interrupt +16h, "inserted") is set, nothing happens. Else it
sets it and schedules a VMM global event (`Schedule_Global_Event`, VMM
service 0Eh) whose handle it keeps at DPC +14h (interrupt +28h). The
event's callback (object 1 +4860h) clears the inserted byte and calls
the DPC's routine. A request that finds the DPC already inserted is
merged into the one pending (`DpcCount` decremented again).

**`ndisMDpc`** (object 1 +4E60h), the global event's routine:

1. Flags & 80000020h (halting, interrupt deregistered): returns without
   calling `MiniportHandleInterrupt`, and the request is gone.
2. The lock byte set: the DPC is queued as deferred work of type 0 (head
   at +19Ch) and the function returns.
3. Else it takes the lock (tag 000A0339h), calls
   `MiniportHandleInterrupt(context)` with block +0Ch, decrements
   `DpcCount`, runs the deferred work and releases the lock.

**`ndisMDpcTimer`** (object 1 +4F80h) runs a DPC deferred in step 2 when
the holder's deferred processing gets to it: it drops it if the flags
have any of 80000022h, queues it again if the lock is taken, else takes
the lock (tag 000A03A4h) and calls `MiniportHandleInterrupt` through the
block's +150h.

So there are four ways a `MiniportHandleInterrupt` the ISR asked for
does not run in time:

1. The flags say halting or deregistered at the event.
2. It was deferred for the lock and the flags then have 2h.
3. The deferred queue is not processed.
4. The global event itself is late, and the request waits, inserted,
   until the VMM gets to it. This one is not NDIS's.

The breadcrumbs' record of a lost one tells them apart: the flags, the
lock dword and tag, the DPC queue head, the inserted byte, `DpcCount`
and the event handle at the moment the driver notices.

**Seen on one Intel Q77 board with the ME disabled: the fourth way,
while the disk runs in PIO mode.** With `C:` in PIO mode, 184 requests
in a boot of 1.17 million interrupts waited 56 to 250 ms, most of them
during FTP gets and SMB copies to the disk. Every record showed flags
00412008h, both work queues empty, the DPC inserted and `DpcCount` 1:
`ndisMIsr` had scheduled the global event and the VMM had not run it,
while it did run the driver's timer (a VMM time-out). The requests were
late, not lost: every `MiniportHandleInterrupt` had `ndisMDpc`'s tag,
and a later interrupt's request merged into the DPC still inserted. With
DMA on for the disk, 19 million interrupts in a 90-minute boot had one
`MiniportHandleInterrupt` each and none was late. In QEMU none is lost
or deferred either. Why the VMM delays the event under disk PIO is not
known. A 50 ms timer bounds the wait whatever the cause.

### Miniport timers

**`NdisMInitializeTimer`** (object 4 +113B0h) zeroes the first 40 bytes
of the `NDIS_MINIPORT_TIMER` and its DPC at +28h, and stores the
function at +48h, its context at +4Ch and the block at +50h (checked).
The DPC's routine is `ndisMTimerDpc` (object 1 +4A20h) for a serialized
miniport. 84 bytes are used.

**`NdisMSetPeriodicTimer`** (object 1 +48F0h) does nothing when a
time-out is already set (handle at +4). Else it keeps the period at +24h
and sets a VMM time-out (`Set_Global_Time_Out`, VMM service 3Ch) whose
callback (object 1 +4920h) clears the handle, runs the DPC routine
directly and sets the time-out again while the period is nonzero.

**`ndisMTimerDpc`**: with the lock free and the flags without bit 2h it
takes the lock (tag 000A0057h), calls `function(NULL, context, NULL,
NULL)`, runs the deferred work and releases the lock. So a miniport
timer runs under the miniport lock, serialized with the other handlers
(verified: the lock byte reads 1 and the tag 000A0057h inside the
callback), and a periodic timer is a lock holder that hands on deferred
work every period. With the lock taken or bit 2h set (during
`MiniportInitialize`) it queues the call as deferred work of type 8
(head at +1BCh), a new entry per call.

**`NdisMCancelTimer`** (object 1 +4AE0h) cancels the time-out
(`Cancel_Time_Out`, VMM service 3Eh) if one is set and clears the handle
and the period. It reports TRUE if a handle was set. It does not touch a
call already queued as deferred work, which can therefore still run
after the cancel (from the code, not observed). The driver keeps its
timer storage in static slots for that reason.

A 50 ms periodic timer is called at intervals of 44 to 76 ms, mean 50.5
ms (verified in QEMU). A few per boot take up to 0.6 s while Windows
starts, and on the Q77 board up to 1.3 s shortly after the driver's
start.

### Offsets

| Where | Offset | What |
| --- | --- | --- |
| block | +0Ch | the miniport's adapter context |
| block | +2Ch | byte: a waiter for the lock (dword read with the lock byte) |
| block | +2Dh | byte: the miniport lock |
| block | +38h | the `NDIS_MINIPORT_INTERRUPT` (checked) |
| block | +3Ch | flags: 2h during `MiniportInitialize`, 20h interrupt not registered, 8000h arms the 15 ms retry of deferred work, 80000000h halting (the last two inferred from their use) |
| block | +150h | `MiniportHandleInterrupt` |
| block | +19Ch, +1BCh | heads of the deferred work queues of type 0 (DPC) and 8 (timer) |
| block | +330h | the 15 ms timer of the deferred work |
| block | +394h | the lock holder's tag |
| interrupt | +34h | the block (checked) |
| interrupt | +14h, +16h, +28h | the DPC, its inserted byte, its VMM event handle (the callback does not clear the handle) |
| interrupt | +38h | byte: `DpcCount` |
| timer | +48h, +4Ch, +50h | function, context, block (checked) |

## Reset

When `MiniportCheckForHang` returns `TRUE`, NDIS calls `MiniportReset`.
For a serialized miniport it then completes every send the miniport had
pended (returned `NDIS_STATUS_PENDING` for and not yet completed), to
the protocol that sent it, without any call from the miniport
(verified). The miniport forgets those packets and never completes them.
The driver's reset sequence is ndis/design.md section 9, and its
`DebugHoldTx` switch produces a reset with sends pending.

What was seen with 31 sends pending during a TCP upload:

- At the entry of `MiniportReset` the packets are still the protocol's
  sends as handed down: `NDIS_PACKET.Private` holds their buffer count,
  length and buffer chain, and the wrapper flags at byte 0x1D
  (`NdisPacketFlags` in NT's layout) are 0x90 or 0x91.
- Right after the reset the protocol sends with the same packets again,
  last pended first. Packets it has not reused yet have `Private` fields
  of zero, as a protocol leaves a packet it got back and reinitialized.
- The upload ends with every byte checked by the server.

A completion of the miniport's own:

- **Inside `MiniportReset`** (`NdisMSendComplete(...,
  NDIS_STATUS_FAILURE)` for each pended packet before the bring-up): no
  fault, and no packet is handed to `MiniportSend` while the driver
  still holds it. NDIS clears bit 0x10 of those packets'
  `NdisPacketFlags`, which it leaves set when it completes them itself.
  It seems to track per packet that the miniport completed it (inferred
  from the flag, not from NDIS's code).
- **After `MiniportReset`** (the same packets completed 2 s later, when
  NDIS has completed them and the protocol has sent some again): a
  protection fault in NDIS at the first call, "An exception 0E has
  occurred at 0028:C001D350 in VxD NDIS(01) + 0000578C". After it TCP/IP
  is dead and Windows hangs at shutdown.

So a miniport that completes pended sends at a reset must do it inside
`MiniportReset`, never later. One that leaves them to NDIS, as NT's DDK
prescribes for a serialized miniport, needs nothing. The driver leaves
them to NDIS.

## DMA memory

On NT, a bus master's `NdisMAllocateSharedMemory` works only after
`NdisMAllocateMapRegisters` has created the miniport's DMA adapter. Both
calls are exported on Windows 98 SE. Windows 98 SE's
`NdisMAllocateSharedMemory` works without `NdisMAllocateMapRegisters`
(verified at every initialization, also after Device Manager's disable
and enable): after `NdisMSetAttributesEx` with
`NDIS_ATTRIBUTE_BUS_MASTER`, the driver's 34 allocations (4 KiB and 32
KiB blocks, cached) succeed without map registers. The driver keeps the
fallback (map registers, then the allocation again) for an NDIS that
refuses, but it has not been needed.

The blocks are physically contiguous and page aligned. In a 256 MB guest
they lie below 16 MiB. Only the alignment (128 bytes) and the 4 GiB
limit are checked at run time.

## Resources

How Windows 98 SE's Configuration Manager assigns memory and I/O ranges
to a PCI function, what it does not know about, and how to keep it off a
range. The driver's defence is the check of core/design.md section 2
("Another decoder in a BAR").

### Assignment

- **At boot** Windows keeps what the BIOS assigned. The device's basic
  configuration (`HKLM\Enum\PCI\...\LogConfig`) asks only for size and
  alignment (BAR0: 128 KiB anywhere in 0-ffffffff, aligned to 128 KiB).
  The BIOS's addresses are a boot configuration, not a requirement. The
  resources are the same at every boot.
- **A disabled device loses its addresses**: a function Windows holds
  disabled (problem 22) has command register 0000 and BAR0 0 although
  its `LogConfig` records the BIOS's address.
- **At an enable** (`CM_Enable_DevNode`, Device Manager) Windows assigns
  the ranges afresh, first fit from the bottom of the space it believes
  free. On the Q77 board the 82579's BAR0 f7200000, BAR1 f7234000 and
  I/O f020 become BAR0 f0000000, BAR1 f0020000 and I/O 1000 every time:
  the first 128 KiB-aligned hole above the graphics card's window
  e0000000-efffffff, and the first I/O above the ISA range. For the
  82574L in QEMU BAR0 moves from feb80000 to 10020000. A reboot gives
  the BIOS's addresses back.
- **Interrupts without ACPI** come from the BIOS's `$PIR` table.
  Windows 98 without ACPI is the tested configuration.

### What Windows does not know about

Windows can only avoid ranges it has been told about. Without ACPI it
has been told about none of the motherboard's: the System board
(`ROOT\*PNP0C01`) has an empty allocation, there is no `BIOS\` device
node at all (nothing is enumerated through the PnP BIOS), and the PCI
bus is `ROOT\*PNP0A03` (`HKEY_DYN_DATA\Config Manager\Enum`, each device
node's `Allocation`). So to the arbitrator every address above RAM that
no visible PCI device has is free, including:

- the chipset's fixed and BIOS-placed ranges (PCI Express configuration
  space, MCHBAR, DMIBAR, RCBA, I/O APIC, HPET, the local APIC, the
  flash),
- the BARs of functions the BIOS has hidden from configuration space.

### The hidden device at F0000000

Seen on one Intel Q77 board with the ME disabled. Its memory map above
RAM: e0000000-efffffff the graphics card's window, f0000000-f0000fff a
device hidden from configuration space, f0001000-f001ffff nobody,
f4000000-f70fffff the graphics card, f7200000-f7234fff the PCH's
devices, `PCIEXBAR` f8000000 (64 MiB), `MCHBAR` fed10000, `RCBA`
fed1c000.

- Physical f0000000-f0000fff answers with no visible device there: reads
  give `e500ba01 00003a2b 00030083 00c00000 1a400000 808cde87 10f00000`
  at offsets 0-0x18, and the first and third dwords change from read to
  read, while f0001000-f001ffff read all ones.
- No function in configuration space has a BAR there (every function of
  every bus read through ports CF8/CFC). The block's first byte reads 01
  and its second ba, the value the BIOS writes into the thermal sensor's
  enable register of the 6 and 7 Series PCH, and its fourth byte moves
  like a temperature: most likely the PCH's thermal reporting device
  (00:1f.6, `TBAR`, 4 KiB), which is absent from configuration space on
  that board. Its identity is not proven, and other boards are not
  surveyed ([ROADMAP.md](../ROADMAP.md)).
- After a disable and enable BAR0 lands there, and both the 82579 and
  the hidden device decode f0000000-f0000fff. Reads of `CTRL`, `STATUS`,
  `CTRL_EXT`, `FEXTNVM`, `EXTCNF_CTRL` and `PHY_CTRL`, all in BAR0's
  first 4 KiB, return the other device's values or a merge of both, the
  82579's software flag never seems to stick, and every write into
  BAR0's first page also reaches the other device. `MDIC`, `ICR`, the
  ring registers and BAR1 work. The function is in D0 throughout, and a
  D3hot-to-D0 function reset does not help. The same cycle in QEMU works
  because its space above RAM is empty.
- `_MapPhysToLinear` hands an existing mapping out again: VMM already
  maps physical dffe0000-f001ffff in one piece (the graphics window and
  128 KiB on either side), so `NdisMMapIoSpace` of BAR0 at f0000000
  returns an address inside that mapping, while BAR1 at f0020000 gets a
  new one. DPMI function 0800h from a Win16 program returns the same
  linear address, which is how `DPMIMAP.EXE` and `PEEK.EXE`
  ([tools/README.md](../tools/README.md)) read such a range.

### Keeping Windows off a range

**The driver** cannot choose its addresses, so it checks them. Before
its first register access it turns its memory decoding off for an
instant and reads one dword of every 4 KiB page of BAR0 and BAR1:
anything but all ones (or 0) is another device, and `MiniportInitialize`
fails with `NDIS_STATUS_RESOURCE_CONFLICT`, an error log entry
(`NDIS_ERROR_CODE_RESOURCE_CONFLICT` with the BAR's address and length)
and two `E` lines naming the address and what it read. The adapter is
then without network until Windows restarts or the range is reserved.
The refusal itself has run only in the host model.

**The user** reserves the range, so that the arbitrator never hands it
out:

1. Control Panel > System > Device Manager > Computer (the top entry) >
   Properties > Reserve Resources > Memory > Add.
2. Start value `F0000000`, end value `F0000FFF` > OK, OK, and OK in
   System Properties.

Or the kit's `RESERVE.REG`, which writes the value Device Manager writes
for that one range, and a restart. It replaces every other reservation,
so the kit's README says to use it only with all four Reserve Resources
lists empty. `RESFREE.REG` empties the list again.

With f0000000-f0000fff reserved, disables and enables on the Q77 board
put BAR0 at f0020000, the next free 128 KiB-aligned address, and BAR1 at
f0001000, the page after the reservation. The driver's check finds
nobody else in either and traffic is normal. On another board the range
is whatever the driver's `E` line names: reserve the 4 KiB page it
names, or the whole BIOS gap it lies in. Reserving the chipset's fixed
ranges as well keeps later moves of any device off them. An untried
alternative is a forced configuration of the adapter at the BIOS's
addresses (Device Manager > the adapter > Resources > "Use automatic
settings" off).

### Where Windows keeps the reservations

**The list is one value.** Reserve Resources is the forced configuration
of a device node of its own, `HTREE\RESERVED\0`: the binary value
`ForcedConfig` of `HKLM\Enum\HTREE\RESERVED\0` (beside `Capabilities`
14000000). The key exists without the value when nothing is reserved.
The Configuration Manager gives that node its forced configuration like
any device's, so the arbitrators hold the ranges, and its `Allocation`
in `HKEY_DYN_DATA\Config Manager\Enum` shows them. Device Manager
changes both the value and the running allocation at once. A `.REG` file
that writes the value takes effect at the next start.

**Its format** is the Windows 9x Configuration Manager's logical
configuration (`LOG_CONF`) as it stores it, all fields little endian:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | version, 00000400 |
| 4 | 4 | priority, 0 (`LCPRI_FORCECONFIG`) |
| 8 | ... | one record per entry: 4 bytes length of the record (these 4 bytes included), 4 bytes resource type (1 memory, 2 I/O, IRQ and DMA entries not measured), the descriptor |
| end | 4 | 0, the end of the list |

| Descriptor | Bytes | Record length |
| --- | --- | --- |
| memory (`MEM_DES` and one `MEM_RANGE`) | count 0001, range size 0014 (2 bytes each), start, end (inclusive, 4 bytes each), flags 0000, 0000, then 20 bytes 0 (the range) | 2c |
| I/O (`IO_DES` and one `IO_RANGE`) | count 0001, range size 000c, start, end (2 bytes each), flags 0000, alias 00, decode 00, then 12 bytes 0 | 20 |

The records follow in the order the entries were added, all types in the
same value. F0000000-F0000FFF alone is these 56 bytes (`RESERVE.REG`):

    00 04 00 00  00 00 00 00                     header
    2c 00 00 00  01 00 00 00                     record length, memory
    01 00 14 00  00 00 00 f0  ff 0f 00 f0  00 00 00 00   MEM_DES
    00 x 20                                      MEM_RANGE
    00 00 00 00                                  end

With every entry removed in Device Manager the value stays, empty: `00
04 00 00 00 00 00 00 00 00 00 00` (`RESFREE.REG`). A `.REG` file
(`REGEDIT4`, with comment lines that Windows 98's `REGEDIT` accepts,
also with `/s`) can only replace the whole value, so it cannot add a
range without dropping the others.

**A second list.** Device Manager's Add also merges the range into
`ReservedRangeList` of
`HKLM\System\CurrentControlSet\Services\Arbitrators\AddrArb` (pairs of
start and end, 4 bytes each, sorted, adjacent ranges merged, and
`IOArb`'s likewise for I/O). That list holds more than the reservations
(option ROMs, devices' BARs). Remove takes nothing out of it, a restart
does not rebuild it, and after `RESERVE.REG` and a restart Windows adds
the range to it on its own. The reservation works without writing it, so
the `.REG` files leave it alone. What reads it is not known.

### The return from MS-DOS mode

"Restart in MS-DOS mode" stops the adapter like a disable, and `EXIT`
starts Windows again without a run of the BIOS. What PCI.VXD (4.10.2222)
does with a network adapter in between, read from its code, from
CONFIGMG.VXD's, from the registers at the DOS prompt in QEMU and from an
Intel Q77 board's after the return:

- **On the way out** NDIS calls the shutdown handler and `MiniportHalt`.
  PCI.VXD then sets the BARs to 0, turns decoding off and puts a
  function with the power management capability into D3. With IRQ
  steering on it also sets the interrupt line register (3Ch) to 0.
- **On the way back** it puts the function into D0. A function without
  `No_Soft_Reset`, such as the 82579 (`PMCSR` 2000), may lose its
  configuration header in that transition, the interrupt line included.
  This is the likely reason why the 82579's interrupt line reads 0 after
  the return. QEMU's 82574L keeps it.
- **The BARs** are assigned afresh, as at an enable ("Assignment" above).
- **The interrupt** is assigned afresh only with IRQ steering. Without
  it PCI.VXD takes the interrupt line as the BIOS's assignment, and an
  interrupt line of 0 on a function with an interrupt pin makes it
  disable the function as hardware (`CM_Disable_DevNode` with
  `CM_DISABLE_HARDWARE`): problem 29, no `DriverEntry`, no network until
  a restart. Display controllers are exempt. In QEMU with steering off
  the adapter comes back, and it gets problem 29 as soon as the register
  is set to 0 at the DOS prompt.

**IRQ steering** is bit 1 of `Options` under
`HKLM\System\CurrentControlSet\Services\VxD\PCI` (Device Manager > PCI
bus > IRQ Steering). `MACHINE.INF` sets it. It needs an interrupt
routing table and a miniport for the interrupt router. The table is
`$PIR` in memory (`IRQTableStatus` 21, skipped with bit 8 of `Options`
set) or comes from the PCI BIOS, by a protected-mode call (22, with bit
5 set) or a real-mode call (23). Windows looks the miniport up under the
subkey `IRQMiniports` by device and vendor ID (`70008086`): the router's
own ID, then the compatible router the table names, then every PCI
device. A table from the PCI BIOS names no router, so only the last
applies there. The newest
Intel entries are the 82801AA and 82801AB. Without a match steering
stays off, `IRQMiniportDataStatus` reads 2 and the tab says "Could not
find IRQ Miniport Data in registry". With one `IRQMiniportDataStatus`
and `IRQMINIPORTStatus` read 20.

The Intel entries name `PCIMP.PCI` with `Instance` 1. That routine
writes the interrupt into the router's configuration register that
`$PIR` gives as the link value, any from 40h up, so it also serves later
Intel chipsets, whose PIRQ registers are 60h-63h and 68h-6Bh. On an
Intel Q77 board (router 8086:1E47, compatible router 8086:27B8, both
without an entry) `$PIR` uses those links, the 82579 on 68h. With an
entry `1E478086` steering runs, the devices keep the interrupts the BIOS
gave them, and the 82579 comes back from MS-DOS mode with its interrupt
and new BARs:

    [HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\PCI\IRQMiniports\1E478086]
    "Name"="Intel Q77"
    "Path"="PCIMP.PCI"
    "Instance"=hex:01,00,00,00

That board ran with `Options` 0122 (on the tab "Get IRQ table using MS
Specification table" cleared, the other boxes ticked) and
`IRQTableStatus` 23. The lookup through `$PIR` (`IRQTableStatus` 21) has
run in QEMU only. The steps for users are in the kit's README
([install/README.md](../install/README.md), "No network after MS-DOS
mode").

## The INF

What a Windows 98 setup INF writes into the registry for an NDIS
miniport, as Windows 98 SE's own network INFs do it, and the choices of
`install/W98E1KE.INF`. `NETEL90X.INF` (3Com EtherLink XL, an NDIS 5
`.SYS` miniport) is the model, `NETE100I.INF` (Intel, NDIS 3) the
comparison.

| Key (`HKR` = the device's driver key) | NETEL90X.INF | NETE100I.INF | W98E1KE.INF | Meaning |
| --- | --- | --- | --- | --- |
| `[Version] Signature` | `"$CHICAGO$"` | `"$CHICAGO$"` | `"$CHICAGO$"` | a Windows 95/98 INF |
| `[Version] Class` | `Net` | `Net` | `Net` | network adapter class |
| `HKR,,DevLoader` | `*ndis` | `*ndis` | `*ndis` | NDIS loads the driver |
| `HKR,,DeviceVxDs` | `el90x.sys` | `E100ISA.vxd` | `W98E1KE.SYS` | the driver file, in `SYSTEM` (dir 11) |
| `HKR,,EnumPropPages` | `"netdi.dll,EnumPropPages"` | same | same | the Advanced property page |
| `HKR,NDIS,LogDriverName` | `"EL90x"` | `"E100IS"` | `"W98E1KE"` | the driver's name in NDIS's log |
| `HKR,NDIS,MajorNdisVersion` (binary) | `00` | `03` | `05` | see below |
| `HKR,NDIS,MinorNdisVersion` (binary) | `0A` | `0A` | `00` | see below |
| `HKR,Ndi,DeviceID` | per model, `"PCI\VEN_10b7&DEV_9050"` | per model | per model | the hardware ID this install section is for |
| `HKR,Ndi\Interfaces,DefUpper` | `"ndis3,ndis4,ndis5"` | `"ndis3"` | `"ndis3,ndis4,ndis5"` | protocol interfaces bound by default |
| `HKR,Ndi\Interfaces,UpperRange` | `"ndis5,ndis4,ndis3"` | `"ndis3"` | `"ndis5,ndis4,ndis3"` | protocol interfaces allowed |
| `HKR,Ndi\Interfaces,DefLower`, `LowerRange` | `"ethernet"` | `"ethernet"` | `"ethernet"` | the medium |
| `HKR,Ndi\Install,ndis3` | the install section | same | `E1K.ndis3` | what NETDI runs for the driver type |
| `HKR,Ndi\params\<name>,...` | media type, flow control, ... | network address, media type, ... | `SpeedDuplex`, `InterruptModeration`, `NetworkAddress` | Advanced properties: `ParamDesc`, `type` (`enum`, `edit`, `int`), `default`, `optional`, `\enum` values |
| `HKR,,<name>,,<value>` | `flowcontrol` "YES", ... | | `SpeedDuplex` "0", `InterruptModeration` "1" | the value the driver reads, written at install so it exists before the Advanced page is ever opened |

**The NDIS version keys.** The NDIS 3 INFs write 3.10 (`03`, `0A`).
`NETEL90X.INF`, although for an NDIS 5 miniport, writes `00` and `0A`.
`W98E1KE.INF` writes 5.0 (`05`, `00`), the version the driver registers
with `NdisMRegisterMiniport`, and that works. The PCnet driver Windows
98 SE installs itself (`pcntn4m.sys`) has `04`, `00`. What `NDIS.VXD`
does with the values is not known.

### What Windows does with the INF

- Device Manager > Update Driver > Have Disk lists the model whose
  hardware ID matches the device, copies the driver from the INF's
  folder to `C:\WINDOWS\SYSTEM` without asking for the Windows CD, and
  asks for a restart.
- It copies the INF to `C:\WINDOWS\INF\OTHER` under the provider's name
  followed by the file's: `W98E1KEW98E1KE.INF`. The driver key's
  `InfPath` is its short name.
- Control Panel > Network > Add > Adapter > Have Disk installs nothing
  for a PCI device Windows already enumerated: it answers "You have
  selected a Plug and Play adapter. Please turn off your machine and
  install the adapter, then turn your machine on again", having copied
  the driver file and nothing else.
- Removing the adapter in Control Panel > Network leaves the INF's copy
  and the driver file. At the restart Windows enumerates the device
  again and its Add New Hardware Wizard installs the driver from the
  INF's copy. With the copy deleted before the restart it offers no
  driver, and the device stays under Other devices.
- The driver key is `Services\Class\Net\nnnn`. NETDI rewrites its
  `DevLoader` from the INF's `*ndis` to `*ndis,*ntkern,*ndis`.
- The device node's `Driver` becomes `Net\nnnn`, its `Class` `Net`, and
  TCP/IP is bound to it by the INF's `DefUpper`.
- The INF has no `DriverVer`: the key's `DriverDate` is the date of the
  files.
- Windows runs the installed copy named by `DeviceVxDs`, not the file in
  the kit's folder.

### Structure of W98E1KE.INF

- `[Manufacturer]` names one models section, `[Intel]`, with the three
  hardware IDs `PCI\VEN_8086&DEV_10D3` (82574L), `DEV_1502` (82579LM)
  and `DEV_1503` (82579V). Each has its install section
  (`E1K_<model>.ndi`) with its `Ndi,DeviceID` and the common `AddReg`
  and `CopyFiles`. A new device ID needs a models line and an install
  section ([adding-a-nic.md](adding-a-nic.md)).
- `Provider` is W98E1KE, and the device descriptions read "Intel ...
  Gigabit Network Connection (W98E1KE)".
- `[SourceDisksNames]` and `[SourceDisksFiles]` name the driver on disk
  1, the folder of the INF.
- `[E1K.params]`, in each model's `AddReg`, holds the Advanced
  properties: `SpeedDuplex` (enum "0" Auto Detect, "1" to "4" 10/100
  half/full, "5" 1000 full, default "0"), `InterruptModeration` (enum
  "0" Off, "1" Low Latency, "2" Balanced, "3" High Throughput, default
  "1"), both with their value written to the driver key, and
  `NetworkAddress` (`edit`, optional, 12 characters, upper case, no
  value unless the user sets one). The driver's side of the keywords is
  ndis/design.md section 8.
- `[E1K.ndis2.delreg]`, in each model's `DelReg`, removes a real-mode
  driver's leftovers from the driver key (below).
- The file has CR LF line ends, and its first 5 lines name the name and
  the version (`tools/gen/check_version.py`).

### Installing over another driver's key

Windows 98 installs a new driver for a device into the driver key the
device already has and does not empty it first: the INF's `AddReg` adds
and overwrites, and whatever the previous driver wrote stays.
`Ndi\Interfaces` `Upper` and `Lower` (the driver type in use) are
written by NETDI, and an existing `Upper` is kept (inferred): a clean
install has `Upper` = `ndis3,ndis4,ndis5`, while a key installed over an
NDIS2 wrapper for the 82579 (a real-mode `E1000.DOS` behind
`e1000nd2.inf`, as Windows 9x QuickInstall sets it up) keeps the
wrapper's `Upper` = `ndis2`, `Ndi\Install` `ndis2`, `Ndi\Remove` and
`NDIS\NDIS2` (`DriverName` `E1000$`, `FileName` `E1000.DOS`). Windows
98's own NDIS2 drivers are declared the same way (`NETAMD.INF`).

With such a key and NetBEUI bound, Windows sets up real-mode networking
over the DOS driver: `PROTOCOL.INI`, `Network\Real Mode Net`
(`LoadRMDrivers`, `netcard`, `transport`) and a line `C:\WINDOWS\net
start` in `AUTOEXEC.BAT`. Once the DOS driver no longer finds its card
that line stops the start before Windows. The Network dialog's OK can
write it again while real-mode entries are left.

`W98E1KE.INF` therefore deletes those entries at every install and
writes `Upper` and `Lower` itself:

    [E1K_82579LM.ndi]
    DelReg=E1K.ndis2.delreg
    AddReg=...

    [E1K.ndis2.delreg]
    HKR,Ndi\Install,ndis2
    HKR,Ndi\Remove
    HKR,NDIS\NDIS2

A `DelReg` line is `root,subkey[,value]` as in Windows 98's own INFs:
with a value name it deletes that value, without one the key with its
subkeys. `HKR` is the driver key, as in `NETTRANS.INF`'s
`[MSTCP.ndi.delreg]`. setupx passes over an entry that does not exist
silently (verified). `Ndi\Remove` is deleted whole, because the INF has
no remove section and the wrapper's names a section of an INF that is no
longer the device's. `Upper` is overwritten rather than deleted, so the
result does not depend on NETDI. The DOS driver's file is not deleted:
nothing loads it once the key no longer names it.

Not observed: a `DelReg` that deletes entries which are present. At the
one reinstall over a wrapper's key that was traced, Update Driver gave
the device a new driver key and removed the old one whole, with the
wrapper's entries, the driver's own values and the protocols bound only
to it. Whether Update Driver always does that when the INF differs is
not known.

## Sources

- `NDIS.VXD` and the network INFs of Windows 98 SE (`NETEL90X.INF`,
  `NET557.INF`, `NETAMD.INF`, `NETE100I.INF`, `NET.INF`,
  `NETTRANS.INF`), copied from a Windows 98 SE installation into
  `ref/win98se/` (gitignored, never committed).
- MinGW-w64's `ddk/ndis.h`, `ddk/wdm.h` and `ntddndis.h` (12.0.0 and
  13.0.0, identical in what is used), which follow the Windows 2000 DDK.
  The Windows 98 and 2000 DDKs themselves are not in `ref/`.
