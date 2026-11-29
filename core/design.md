# core/ design

The contracts of the portable part of W98E1KE: the OS interface, the
hardware state and the family table, the rings, the receive filter, the
link state machine, the statistics, the 82574L's sequences and the host
tests' register model. It is the reference for whoever changes `core/` or
calls it from `ndis/`. The hardware facts these rest on are in
[docs/hw/82574.md](../docs/hw/82574.md) and
[docs/hw/pch2.md](../docs/hw/pch2.md), cited by section. Design
directions are cited by number from [docs/design.md](../docs/design.md),
"Implementation directions".

Contents: 1. Rules, 2. The OS interface, 3. State and families,
4. Rings, 5. Interrupt registers, 6. Receive filter, 7. Link,
8. Statistics, 9. The 82574L, 10. pch2, 11. Host tests.

## 1. Rules

- `core/` includes nothing of NDIS or of a C library beyond
  `<stdarg.h>` and `<stddef.h>` (direction 4). It is compiled by the host's
  gcc for `make test` and by MinGW into the driver with the driver's flags
  (docs/toolchain.md section 3): no floating point, every variable with an
  initialiser.
- The caller owns all memory: `struct e1k_hw`, the queue structures, the
  descriptor rings and the buffers. `core/` allocates nothing.
- The caller serializes calls. In the driver every call runs under NDIS's
  serialization of the miniport (`MiniportInitialize`, the handlers,
  `MiniportHandleInterrupt`), except the ISR's `e1k_irq_read` and
  `e1k_irq_disable`, which touch only `ICR` and `IMC`.
- Every wait has a timeout and logs the register it waited on, its last
  value and what it waited for (direction 7): `e1k_poll`, the MDIC loop.
- Results are `E1K_OK` or a negative `E1K_ERR_*`, logged where they arise.

## 2. The OS interface

`core/os.h`: `os_rd32`, `os_wr32` (32-bit accesses only, because QEMU's
model implements no narrower ones, docs/hw/82574.md section 7), `os_flash_rd16`,
`os_flash_wr16`, `os_flash_rd32`, `os_flash_wr32` (the PCH's flash
registers in BAR1, `hw->bar1`, where `HSFSTS` and `HSFCTL` are 16-bit registers
and are accessed with 16 bits, as both references do on pch2),
`os_pci_read`, `os_pci_write` (the adapter's PCI configuration space, 1, 2
or 4 bytes, and only from `MiniportInitialize`: the driver's version calls
NDIS, which the shutdown handler may not), `os_udelay`,
`os_msleep`, `os_log` (levels E, W, I, D), and the barriers `os_mb`,
`os_wmb`, `os_rmb` (a locked add on i386: a full barrier without SSE
state). None of them sleeps: the driver's `os_msleep` busy-waits on the
TSC, because core/ also runs from `MiniportReset` and the shutdown
handler. `ndis/os_ndis.c` implements it for Windows 98, and the host tests'
`core/tests/model.c` does so with the register model and a virtual clock.
Every register write of `core/` goes through `e1k_wr32` (`core/hw.c`),
which is `os_wr32` but on an 82579 whose ME runs (section 10, "Register
writes").

**PCI power state** (`core/pci.c`, our own code after the PCI Power
Management 1.2 specification). `e1k_pci_power_up`, called by
`MiniportInitialize` before BAR0 is mapped, walks the capability list to
the power management capability and logs `PMC` and `PMCSR` (an `I` line
`PCI power management at c8: PMC .... PMCSR .... (Dn)`). In D0 it writes
nothing. In another state it saves the type 0 header, writes `PMCSR` with
D0, `PME_En` 0 and `PME_Status` cleared, waits 10 ms (the D3hot to D0
recovery time) and, if the transition reset the header (`No_Soft_Reset`
clear: BAR0 or the command register's decode bits differ), writes back
the cache line size and latency timer, BAR0-BAR5, the ROM BAR and the
interrupt line, the command register last. Each step is a `W` or `I`
line. The PCI cores of Linux and FreeBSD do the same before a driver's
probe and after a resume (Linux's `pci_enable_device` and
`pci_restore_state`, FreeBSD's `pci_cfg_restore`). Windows 98 makes no such
promise to an NDIS miniport without power management (section 10,
"Re-enable"). `e1k_pci_pm_reset` is a function reset by D0 to D3hot
(10 ms) to D0 (10 ms) with the same save and restore. It refuses
(`E1K_ERR_UNSUPPORTED`) without the capability or with `No_Soft_Reset`
set, where the transition resets nothing. Linux resets the 82579 this way
when asked to (`pci_pm_reset`), and it marks the 82579's advertised FLR
broken (`quirk_no_flr`), which is why the driver does not use the
Advanced Features FLR.

**Another decoder in a BAR** (`e1k_pci_bar_check`, `core/pci.c`, our own
code). Windows 98 places BARs without knowing the motherboard's ranges
or hidden devices, and after a disable and enable it put the 82579's BAR0
onto one (docs/windows98-ndis.md "Resources"). `MiniportInitialize` calls the check
for BAR0 right after mapping it, before the first register access, and
for the pch2 family for BAR1 after mapping that: the command register's
memory decoding off, one 32-bit read at offset 0 of every 4 KiB page
(`os_rd32` or `os_flash_rd32`), the command register back as it was. With
our decoding off nobody should answer: an unclaimed read gives all ones
on the PCH (and all ones or 0 in QEMU), so any other value is another
device: two `E` lines with the BAR, the first page that answered, its
value and the number of such pages, and `E1K_ERR_CONFLICT`, on which the
driver fails the initialization (ndis/design.md section 2). Otherwise a
`D` line `PCI: nothing else answers in BAR0 ... (32 pages)`. A device
that reads 0 at offset 0 of each of its pages is not seen. The ME, where
it runs, reaches the MAC inside the PCH, not through the BAR, so the
instant without decoding does not disturb it. Neither reference has the
check: Linux and FreeBSD assign resources from the firmware's
tables, which name such ranges.

## 3. State and families

`struct e1k_hw` (`core/e1k.h`) holds the mapped BAR0 (and BAR1 for pch2),
the configuration the caller sets (speed and duplex, the ITR value), the
family table, the family's `MTA` size (`mta_regs`: 128, pch2 32), the
permanent and the current address, the link as last seen, the filter and
`RCTL`, the multicast list and the `MTA` as written, the causes used
(`hw->ims`), the 64-bit statistics and pch2's own state (`hw->pch2`).

`e1k_hw_attach` picks the family by PCI ID: 8086:10D3 is the 82574L
(`core/hw/82574.c`), 8086:1502 and 8086:1503 the 82579LM and V
(`core/hw/pch2.c`). Attach touches no register (the caller maps BAR0
after it). A family is a `struct e1k_hw_ops`: `reset`,
`read_mac_addr`, `init_hw`, `setup_link`, `link_change`, `release`. The
order of a bring-up is the caller's: `e1k_hw_reset`,
`e1k_hw_read_mac_addr` (sets `addr` = `perm_addr`, and the caller may then
replace `addr` with a locally administered one), `e1k_hw_init`,
`e1k_rx_init`, `e1k_tx_init`, `e1k_set_filter` (the `RCTL` write comes
last, and the PCH needs that order: its jumbo workaround clears `SECRC`,
docs/hw/pch2.md section 9), then the caller's interrupt enable. `e1k_hw_stop` masks
interrupts, turns receive and transmit off, waits 10 ms, resets and gives
control back to firmware (`CTRL_EXT.DRV_LOAD` cleared).

What a new family of the e1000e line needs, inside and outside this
table, is in [docs/adding-a-nic.md](../docs/adding-a-nic.md).

## 4. Rings

One receive and one transmit ring of 256 descriptors (`E1K_RX_RING_SIZE`,
`E1K_TX_RING_SIZE`, powers of two), one 2 KiB buffer per descriptor, the
buffers fixed for the life of the ring (docs/design.md "The data path"). Positions are
`next_to_use` and `next_to_clean`. One descriptor always stays unused, so
equal positions mean empty: used = (ntu − ntc) mod n, free = n − 1 − used.

**Receive: extended descriptors** (`RFCTL.EXTEN`, `RCTL.DTYP` 00), the
format Linux and FreeBSD use on every e1000e part including the PCH, and
which QEMU implements (docs/hw/82574.md section 6). The write-back
overwrites all 16 bytes, so `e1k_rx_done` writes the buffer address again
and clears `staterr` and the length dword before the descriptor goes back.
`e1k_rx_init` sets `RFCTL.EXTEN` before anything writes `RCTL` (QEMU fixes
the format when `RCTL` is written with `EN`, section 7), programs
`RDBAL`/`RDBAH`/`RDLEN`/`RDH`/`RDT`, `RDTR` = `RADV` = 0 (no receive delay:
the throttle alone moderates, docs/design.md "Latency and interrupts"), `RXCSUM` = 0, `ITR`, and
gives all descriptors but one to the hardware: `RDT` = `next_to_clean − 1`.
`e1k_rx_peek` returns the next descriptor with `DD` (barrier, then the
length and `staterr`), `e1k_rx_done` re-arms it, `e1k_rx_give_back` moves
`RDT` to the last one re-armed (barrier first). A frame is good when
`staterr` has `EOP` and none of the frame errors (`CE`, `SE`, `SEQ`, `CXE`,
`RXE`), which the caller checks.

**Transmit: legacy descriptors**, one per frame, command `EOP | IFCS | RS`
(the hardware adds the FCS and pads short frames, `TCTL.PSP`, and `RS` makes
it write `DD` back for every frame). `e1k_tx_init` programs the ring, `TIDV`
= `TADV` = 0 (no `IDE` in the descriptors), `TIPG` 8/8/6, then `TCTL` = `EN
| PSP | CT 15 | COLD 63 | RTLC`. `e1k_tx_post` fills the descriptor of
`next_to_use` (the caller has copied the frame into that buffer),
`e1k_tx_kick` writes `TDT` after a barrier. QEMU transmits inside the `TDT`
write (docs/hw/82574.md section 7), so the caller's own record of the
frame must be complete before the kick. `e1k_tx_reclaim` returns the
oldest posted descriptor once it has `DD`, with its status (`EC`, `LC` for
excess and late collisions).

## 5. Interrupt registers

`hw->ims` is `E1K_ICR_MASK_USED`: `TXDW | LSC | RXSEQ | RXDMT0 | RXO |
RXT0`, Linux's and FreeBSD's INTx mask plus `RXO` (docs/hw/82574.md
section 5). `e1k_irq_enable` writes it to `IMS`, `e1k_irq_disable` writes
all ones to `IMC`, `e1k_irq_read` reads `ICR` (which clears it, masked
causes included), `e1k_irq_raise` writes `ICS`. No auto-mask (`IAM`,
`CTRL_EXT.IAME` stay 0): the ISR masks with an explicit `IMC`, as FreeBSD
does. How the driver uses these is ndis/design.md "Interrupts". The
`ITR` value for a rate is 10^9 / (rate × 256): 50,000/s gives 78 (low
latency, `E1K_MOD_DEFAULT`, also for a value out of range), 20,000/s
gives 195 and 8,000/s gives 488 (`e1k_itr_for_moderation`). QEMU raises
anything below 500 to 500 (docs/hw/82574.md section 7), so the VM shows
nothing about latency.

## 6. Receive filter

Directed frames pass through `RAR0`, always (`e1k_set_rar0`, `AV` set).
Multicast goes through the hash table, 4096 bits (128 registers) on the
82574L and 1024 bits (32 registers) on the PCH: with `RCTL.MO` 00 the
hash is the top bits of the destination address taken as a 48-bit number
with its first byte least significant, bits 47:36 `(addr[5] << 4) |
(addr[4] >> 4)` for 128 registers and bits 47:38 `(addr[5] << 2) |
(addr[4] >> 6)` for 32. The bit set is `MTA[hash >> 5]` bit `hash & 31` (`e1k_mta_hash`,
`e1k_mta_hash_n`, Intel's `e1000_hash_mc_addr_generic` with filter type 0
and `mta_reg_count`). Only the family's registers are written. The list (at most 32
addresses) is kept in `hw->mc_list` and hashed into the table only while
`E1K_FILTER_MULTICAST` is on, and otherwise the table is empty.
`e1k_rctl_for_filter` gives `RCTL` = `EN | SECRC` (2 KiB buffers: `BSIZE`
00, `BSEX` 0, no `LPE`, `RDMTS` half, `DTYP` 00, `MO` 00), plus `BAM` for
broadcast, `MPE` for all-multicast, `UPE | MPE | BAM` for promiscuous.
Receive stays enabled with no filter flag at all (Intel's "never disable
receive once enabled" erratum, docs/hw/82574.md section 4), and the caller
drops what it does not want.

## 7. Link

Two states, down and up. `e1k_link_update` reads `STATUS`: `LU`, speed
from bits 7:6 (00 10, 01 100, 1x 1000), `FD` (docs/hw/82574.md section
4). A change of state, speed or duplex runs the family's `link_change`
and returns `E1K_LINK_WENT_UP` (also for a new speed while up) or
`E1K_LINK_WENT_DOWN`. The caller calls it on `LSC` or `RXSEQ`, at the
end of its initialization and periodically: QEMU raises no `LSC` after a
reset or when the link drops for autonegotiation (section 7), and an
up-down-up between two looks is invisible. A family whose `link_change`
could not finish (pch2: the software flag was busy beyond its short
wait, section 10) sets `hw->link_work_pending`. `e1k_link_update` then
runs `link_change` again at its next call with the link up and no change
of state, so the work is retried by the next `LSC` or periodic check
instead of a long busy-wait. A transition clears the flag.

## 8. Statistics

`e1k_stats_update` adds the clear-on-read 32-bit counters (`CRCERRS`,
`ALGNERRC`, `RXERRC`, `MPC`, `SCC`, `ECOL`, `MCC`, `LATECOL`, `COLC`,
`GPRC`, `GPTC`, `RNBC`, `RUC`, `ROC`) into 64-bit sums.
`e1k_stats_clear_hw` reads them once and keeps the sums (after a reset).
QEMU counts only some of them (`GPRC`, `GPTC`, `RUC`, `ROC` among these)
and never the error counters (docs/hw/82574.md section 7).

## 9. The 82574L

`core/hw/82574.c` follows Intel's shared code (FreeBSD `e1000_82571.c`,
`e1000_mac.c`, `e1000_phy.c`) step by step in its own code (direction 5).
The steps are docs/hw/82574.md sections 2 to 4.

- **reset**, in this order:
  1. `CTRL.GIO_MASTER_DISABLE` and the poll of
     `STATUS.GIO_MASTER_ENABLE` (800 × 100 µs, and a timeout is logged
     and the reset goes on).
  2. `IMC` all, `RCTL` 0, `TCTL` = `PSP`, flush, 10 ms.
  3. The MDIO software ownership (`EXTCNF_CTRL` bit 5, 10 tries 2 ms
     apart).
  4. `CTRL.RST`, then ownership released.
  5. `EECD.AUTO_RD` polled (10 × 1 ms, a timeout fails the reset).
  6. 25 ms for the PHY configuration.
  7. `IMC` all and an `ICR` read.
- **read_mac_addr**: `RAL0`/`RAH0` as the NVM auto-read left them. If `AV`
  is clear or the address is not a unicast one, NVM words 0 to 2 through
  `EERD` (100,000 × 5 µs per word).
- **init_hw**, in this order:
  1. `CTRL_EXT.DRV_LOAD`.
  2. The fixed bits of `e1000_initialize_hw_bits_82571` (`TXDCTL0/1` bit
     22, `TARC0` bits 30:27 clear and bit 26 set, `CTRL` bit 29 clear,
     `CTRL_EXT` bit 23 clear and 22 set, `GCR` bit 22, `GCR2` bit 0).
  3. `VFTA` cleared, `RAR0` = `hw->addr`, `RAR1`..`RAR14` cleared and
     `MTA` cleared.
  4. The PHY ID (expected 0x01410CB1, a warning otherwise).
  5. `CTRL.SLU`.
  6. The M88 set-up of the BM PHY: register 16 (MDI/MDI-X automatic,
     polarity correction on, downshift off and committed, then on),
     registers 29 = 3 and 30 = 0, and a commit, i.e. `BMCR.RESET`.
     Registers above 15 are written after page 0 in register 22.
  7. The link set-up.
  8. `TXDCTL0` with `GRAN`, `WTHRESH` 1 and bit 22.
  9. The statistics read away.
- **setup_link**: autonegotiation advertises the modes of `SpeedDuplex`
  (section 10, "Link modes"): 0.4 and 0.9 from `e1k_autoneg_advertised`,
  no pause, then `BMCR.ANENABLE | ANRESTART`. `CTRL.FRCSPD`, `FRCDPX`,
  the speed, `FD` and `ASDE` are clear. The result comes later and is read
  from `STATUS`. An `I` line shows the advertisement unless `SpeedDuplex`
  is 0 (then `D`). With `ForceLink` and `SpeedDuplex` 1-4
  (`E1K_LINK_FORCED`): `CTRL.FRCSPD | FRCDPX` with the speed and `FD`,
  and `BMCR` with speed and duplex and `RESET`.
- **MDIC**: address 1, polled every 50 µs up to 1,920 times. Not ready,
  the error bit or a reply for another register fails the access, logged
  with `MDIC`.
- **release**: `CTRL_EXT.DRV_LOAD` cleared.

Deviations from the shared code, with their reason:

| Left out or changed | Reason |
| --- | --- |
| 802.3x flow control: Intel defaults to "full" on this family, but the driver advertises no pause and leaves `CTRL.RFCE`/`TFCE` and the watermarks at 0 (`FCAL`, `FCAH`, `FCT`, `FCTTV` are written as Intel writes them) | The family exists for the VM, where pause frames do not occur. Resolving pause after link-up (`e1000_config_fc_after_link_up`) is code that only real 82574L cards would test. QEMU sets `RFCE`/`TFCE` itself when its autonegotiation completes |
| The PHY reset at probe (`CTRL.PHY_RST`) | QEMU only sets `STATUS.PHYRA`, and the MAC reset and the BMCR commit cover the VM |
| The NVM checksum check, the identification LED, `PBA` and the watermarks of Linux's `e1000e_reset`, `GCR.L1_ACT_WITHOUT_L0S_RX` (Linux and FreeBSD contradict each other) | Not needed in the VM, and real 82574L cards are not a target |
| Linux's 82574 errata of docs/hw/82574.md section 4 beyond the fixed bits (PHY hang check, ASPM, descriptor flush) | Real hardware only |
| Transmit is enabled at once, not when the link comes up (as Linux does) | FreeBSD does the same, and the driver's hang check only counts while the link is up |

## 10. pch2

`core/hw/pch2.c` (ownership, probe, MAC reset, init, link set-up, link
change, release), `core/hw/pch2_phy.c` (PHY access, power-on, PHY reset
and what follows it, the 82579 workarounds) and `core/hw/pch2_nvm.c`
(the NVM in the flash, read only), with `core/hw/pch2.h` (registers,
timeouts, the functions the three share). They are ported from Intel's
BSD-3 shared code in FreeBSD (`e1000_ich8lan.c`, `e1000_phy.c`,
`e1000_mac.c`, `e1000_nvm.c` at the pin of docs/hw/README.md) and keep
Intel's notice under the line `SPDX-License-Identifier: BSD-3-Clause`.
Each function names the reference functions it follows. The sequences are
docs/hw/pch2.md, cited by section, and Linux e1000e was
read for behaviour only.

**The table.**

- **attach** (no register access): `mta_regs` 32, `hw->pch2` cleared.
- **reset**: the first call runs the probe (docs/hw/pch2.md section 2).
  BAR1 is required, with `GFPREG` (6.1). `FWSM`, `EXTCNF_CTRL`, `CTRL`,
  `CTRL_EXT`, `STATUS`, `FEXTNVM` and `PHY_CTRL` are logged. Then come
  the PHY power-on flow (5.1) with the accessibility check (5.4), the
  LANPHYPC toggle (5.2) and the generic PHY reset (5.5), the PHY ID (5.6,
  0x01540090 required), and the NVM checksum, checked and only logged
  (6.6). Then the MAC
  reset of section 7 with `PBA` = 26 before it (8.1): master disable,
  `IMC`, `RCTL` 0, `TCTL` = `PSP`, 10 ms, `CTRL.PHY_RST` with the reset
  unless `FWSM` blocks it (gated on a non-managed 82579), the software
  flag across `CTRL.RST`, 20 ms, `FEXTNVM3`, `get_cfg_done` and the
  post-PHY-reset steps (5.7: slow mode, MSE, host wake-up off, the
  software LCD configuration and the OEM bits when `FEXTNVM` bit 27 asks
  for them, ungate, the LPI timer), `IMC`, `ICR`, `KABGTXD`. A reset
  while the link was up sets `link_work_pending`, with or without the PHY:
  a PHY reset puts K1 back on, and the transmit set-up after any reset
  (`e1k_tx_init`) writes `TIPG.IPGT` 8 where 10 Mbit/s half duplex needs
  0xFF.
- **read_mac_addr**: `RAL0`/`RAH0`. Without `AV` or not unicast, NVM
  words 0-2 of the valid bank through the flash (6.5).
- **init_hw**, in this order:
  1. `DRV_LOAD`, `WUC` = `WUFC` = 0 (8.1).
  2. The bits of `e1000_initialize_hw_bits_ich8lan`.
  3. `RAR0`, then `SHRA[0-3]` cleared under the flag and checked (the ME
     may lock them), and 32 `MTA` registers cleared.
  4. `setup_link`.
  5. The jumbo workaround with "off" (10 item 7).
  6. `TXDCTL0/1` (`WTHRESH` 1, `GRAN`, `PTHRESH` 31).
  7. `GCR` with the no-snoop bits clear and bits 31:6 set (both
     references write `~PCIE_NO_SNOOP_ALL`).
  8. `RO_DIS`, statistics cleared, `VET` 0x8100.
- **setup_link** (8.3, 8.4), unless `FWSM` blocks the PHY:
  1. `CTRL.SLU`, Kumeran 0x4 and 0x9, and the 82577-family set-up: CRS on
     transmit, downshift, MDI/MDI-X in 0.18 (automatic when
     autonegotiating, manual MDI with a forced speed, below), 0.9 as the
     hardware has it.
  2. EEE off (below).
  3. Either autonegotiation restarted with the modes of `SpeedDuplex`
     in 0.4 and 0.9 ("Link modes" below). 0.4's pause bits are clear,
     0.9's 1000 half is clear and its other bits are kept. An `I` line
     `autonegotiation (speed/duplex n, modes m): advertising 0.4 / 0.9,
     PHY control 0.0` is logged unless `SpeedDuplex` is 0, then `D`.
  4. Or speed and duplex forced on MAC and PHY with `ForceLink` and
     `SpeedDuplex` 1-4 (`E1K_LINK_FORCED`): K1 by the forced speed under
     one software flag (below), `CTRL` with `FRCSPD`, `FRCDPX`, the speed
     and `FD`, `ASDE` clear, `SLU` kept, then 0.0 with autonegotiation
     off, the speed and duplex bits and no reset or restart
     (`e1000_phy_force_speed_duplex_82577`), and 0.0 and 0.18 read back
     for an `I` line (`link forced ...`, with MDI/MDI-X and K1).
  5. `FCTTV`, `FCRTV_PCH` and 769.27 with the pause time as Intel writes
     them and the watermarks 0.
- **link_change**: on link up, with one software flag for the whole job
  (short wait, below):
  1. When autonegotiating and 0.26 shows a link by parallel detection
     (link, no autonegotiation complete, 10 or 100) while `STATUS` shows
     another speed or full duplex, the MAC is forced to 0.26's speed at
     half duplex (`FRCSPD`, `FRCDPX`, `ASDE` and `FD` clear), with a `W`
     line with both, `hw->link` corrected (the `link up` line shows the
     corrected one) and `mac_forced` set (docs/hw/pch2.md section 11).
  2. `TIPG.IPGT` and EMI 0x3412 by speed and duplex (10 item 5), K1 off
     at 1000 and 100 Mb/s or the K1 beacon at 10 by the link's speed in
     `STATUS` (item 4, below), the half-duplex preamble (item 9), EEE
     off again.
  3. A `D` line with 0.26 and 770.17 after autonegotiation, an `I` line
     when 0.26 shows no autonegotiation complete (parallel detection
     against a forced partner), and with a forced speed an `I` line with
     0.0, 0.1, 0.26 and 770.17.

  On link down only the MAC's speed is freed again if it was forced so
  (`FRCSPD`, `FRCDPX` cleared, an `I` line). A reset clears `mac_forced`.
- **link diagnosis** (`e1k_hw_link_diag`, `pch2_link_diag`): one `I`
  line with `CTRL`, `STATUS`, `SpeedDuplex` (`forced` with `ForceLink`)
  and PHY 0.0, 0.1 (read twice), 0.4, 0.9, 0.5, 0.18, 0.26, 770.17,
  under one software flag with the short wait
  (else `CTRL` and `STATUS` only). The NDIS side logs it when the link
  stays down (ndis/design.md, `MiniportCheckForHang`).
- **release**: `DRV_LOAD` cleared, `WUC` = `WUFC` = 0. With
  `e1k_hw_stop`'s interrupt mask, receive and transmit off, 10 ms and
  reset (with the PHY unless blocked) this is docs/hw/pch2.md section 12's
  recommendation: the PHY stays powered, `PHY_CTRL` and the OEM bits are
  left alone, no suspend workarounds.

**Link modes** (both families, `e1k_autoneg_advertised` in `core/hw.c`,
`E1K_LINK_FORCED` in `core/e1k.h`). `SpeedDuplex` chooses what
autonegotiation advertises, Intel's `phy.autoneg_advertised` mask
(`E1K_ADV_*`), and autonegotiation stays on for every value:

| `SpeedDuplex` | Modes | 0.4 (selector 1, no pause) | 0.9 bits 9:8 |
| --- | --- | --- | --- |
| 0 | 10/100 half and full, 1000 full | 01E1 | 1000 full (0200) |
| 1 | 10 half | 0021 | none |
| 2 | 10 full | 0041 | none |
| 3 | 100 half | 0081 | none |
| 4 | 100 full | 0101 | none |
| 5 | 1000 full | 0001 | 1000 full (0200) |

1000 half is never advertised (Intel's code refuses it). Forcing (0.0
with autonegotiation off, `CTRL.FRCSPD`/`FRCDPX`) happens only with the
registry's hidden `ForceLink` = 1 and `SpeedDuplex` 1-4 (`hw->force_link`,
ndis/design.md section 8). `ForceLink` with 0 or 5 is ignored (1000BASE-T
cannot be forced, and a `W` line at `MiniportInitialize` says so). Everything that
depends on a forced link (manual MDI in 0.18, K1 before forcing, the
`link-up work, forced` line, no MAC-to-PHY speed correction) goes by
`E1K_LINK_FORCED`, so a restricted advertisement behaves as `SpeedDuplex`
0 does: automatic MDI/MDI-X, parallel detection handled as in **link_change** above. A
partner that offers none of the advertised modes gives no link (the link
diagnosis shows 0.4, 0.9 and the partner's 0.5). Forced mode and the
link by parallel detection are a known limitation on the 82579: a forced
speed gets no link against an autonegotiating switch port, and a link by
parallel detection passes no traffic (docs/hw/pch2.md sections 8.4 and
11, `ROADMAP.md`). The forced code and its diagnostics stay for that
work.

**Re-enable** (Device Manager's disable and enable: `MiniportHalt`, then
a new `MiniportInitialize` on the same hardware without a reboot). The
halt leaves the controller as docs/hw/pch2.md section 12 says: MAC and
PHY reset (K1 back on), the software flag free, `GATE_PHY_CFG` clear,
`DRV_LOAD` clear, `WUC`/`WUFC` 0, the PHY powered, `PHY_CTRL` and the
LANPHYPC override untouched, the PCI function in D0. On a Q77 board
Windows gave the function new resources at the enable, with BAR0 at
f0000000, and f0000000-f0000fff is also decoded by a device hidden from
configuration space (docs/windows98-ndis.md "Resources"). Before the
driver wrote anything, `CTRL` read e600ba00 to e800ba01, `CTRL_EXT`
10e00000 or 10f00000, `STATUS` 00030083 to 006b0483 with bits 16-23
changing, `EXTCNF_CTRL`, `FEXTNVM` and `PHY_CTRL` 00000000: the hidden
device's registers, at times with the 82579's bits merged in (`CTRL`
e810ba40 = e800ba00 | 00100240). The software flag then seems lost or
never sticks, the link-up work (K1 off, `TIPG`) never runs and traffic
is slow, while `MDIC`, the rings and BAR1 work. `PMCSR` reads 2000 (D0)
and `FWSM` 60000040 throughout. Neither the driver's resets nor the
function reset below help, and a reboot cures it. The cause is the
overlap, not the function's power state. The driver refuses such
resources (section 2, "Another decoder in a BAR"). The D0 check and the
function reset stay as guards for a controller that Windows leaves
outside D0 or that its reset cannot repair, which has not been seen
(docs/decisions.md). The guards, in their order:

1. `MiniportInitialize` puts the function into D0 first (section 2,
   "PCI power state"), and its `I` line shows the state Windows left.
2. It checks BAR0 and BAR1 for another decoder before any register
   access (section 2, "Another decoder in a BAR") and fails on one.
3. The probe (only in the first reset, from `MiniportInitialize`)
   checks the software flag: with `FWSM.FW_VALID` clear nothing but the
   driver takes it, so a take that ran out or a flag found clear at its
   release (`flag_timeouts`, `flag_lost`) during the probe means a
   controller that its reset cannot repair. Then once: an `E` line,
   `e1k_pci_pm_reset` (D3hot to D0 resets the MAC and reloads it from
   the NVM as a power-on does, but the PHY is not reset by it, so the
   probe's LANPHYPC flow and PHY reset follow), `pm_resets` counted, and the
   probe again, with an `I` line when the flag then holds and an `E`
   line when it still does not (the driver then goes on as before,
   degraded, rather than leave the PC without its only network). With
   the ME running a lost flag is not taken as this sign.

The link set-up also powers the PHY up (`e1000_power_up_phy_copper`,
which Linux's `e1000e_power_up_phy` calls at open
and resume): 0.0's power-down bit is cleared, with a `W` line, when it
is set. Nothing of ours sets it.

**Ownership** (design direction 6: never fight the management engine). Every PHY and Kumeran access goes
through `pch2_phy_*`/`pch2_kmrn_*`: the `_locked` ones refuse to run
(logged, `E1K_ERR_PARAM`) unless `hw->pch2.flag_held`, the others take
and release `EXTCNF_CTRL.SWFLAG` around one access as the shared code's
non-locked variants do. The flag (docs/hw/pch2.md 3.1): poll until free,
set, poll until it sticks, and each timeout logs `EXTCNF_CTRL` and `FWSM`.
`pch2_reset_blocked` is `e1000_check_reset_block_ich8lan` (31 reads of
`FWSM` 10 ms apart, logged when blocked). No PHY reset, LANPHYPC toggle
or autonegotiation restart through the OEM bits happens while it reports
a block. Nothing writes the NVM: `pch2_nvm.c` starts read cycles only.

**PHY addressing** (`e1000_get_phy_addr_for_hv_page`, both references):
page 0 is at PHY address 2, the port pages 768 and up at PHY address 1.
For a register above 15 the page is first written to register 31 at
address 1 (page 768 as 0). The wake-up page 800 and the debug pages 1-767
are refused, because standard frames without wake-up never need them. An entry
of the NVM's PHY configuration (5.7) on such a page is logged as a
warning and skipped, not fatal. After every `MDIC` transaction the
driver waits 100 µs.

**Register writes** (docs/hw/pch2.md section 10, item 10). When the probe
finds `FWSM.FW_VALID` set (the ME runs), it sets `hw->wr_arbiter_wa`:
then every register write (`e1k_wr32`) first polls `FWSM.PCIM2PCI` (bit
24, set while the ME accesses the MAC registers) every 50 µs until it is
clear, at most 2,000 times (100 ms, after which the write is made anyway, the
first timeout logged and `arbiter_timeouts` counted). The ring tails
(`RDT` in `e1k_rx_give_back`, `TDT` in `e1k_tx_kick`) are also read back: a
different value stops that ring's engine (`RCTL.EN` or `TCTL.EN` off),
logs an `E` line and sets `hw->tail_error`, on which the driver resets
the adapter (ndis/design.md section 9). `e1k_hw_reset` clears it. The
behaviour is Linux's (`__ew32_prepare`,
`e1000e_update_rdt_wa`, `e1000e_update_tdt_wa` under
`FLAG2_PCIM2PCI_ARBITER_WA`, set for pch2 with `FW_VALID`). FreeBSD has
no such workaround, and the code is our own.
Without `FW_VALID` nothing changes: one flag test per write.

**Busy waits.** Everything in `core/` busy-waits (section 2), and on
Windows 98 every place the driver runs after `MiniportInitialize` is a
DPC-level context: `MiniportHandleInterrupt`, the NDIS timer behind
`MiniportCheckForHang`, `MiniportReset`, the shutdown handler. An NDIS
timer or work item would not help: the timer callback runs at the same
level, and a work item would run beside the serialized handlers, which
`core/` forbids (section 1). So the long waits are bounded where they
recur, and left at the references' values where they are rare:

| Path | Waits | Worst case |
| --- | --- | --- |
| `link_change` (each link-up, from the DPC or `CheckForHang`) | one software flag with 2 ms to be free and 10 ms to stick (`PCH2_SWFLAG_FAST_*`) instead of 100 ms and 1 s, and about 12 PHY accesses of an `MDIC` poll plus 100 µs each | about 5 ms (30 `MDIC` transactions in the model), at most about 17 ms. A busy flag leaves `link_work_pending` after 12 ms and the next `e1k_link_update` (`LSC` or the 2 s check) retries. A failed `MDIC` (96 ms, a hardware fault) is logged and not retried |
| reset, init, setup (`MiniportInitialize`, `MiniportReset`, halt, shutdown) | the references' timeouts: the flag 100 ms + 1 s per take, `FWSM` 300 ms per check while blocked, `LAN_INIT_DONE` 150 ms, the flash 10 s per cycle while the ME holds it, the fixed 10-50 ms pauses | with an idle ME about 85 ms for the first reset (the probe), 65 ms for a reset, 10 ms for init, 75 ms for halt (virtual time of the host model, whose `MDIC` answers at the first poll). It takes seconds only when the ME blocks or holds a resource, which the logs then show |

The time the link-up work and `MiniportReset` take on hardware is
unmeasured (`ROADMAP.md`).

**Deviations from the references**, with their reason:

| Left out or changed | Reason |
| --- | --- |
| The link-change software flag wait is 2 ms + 10 ms with a retry at the next link check, not 100 ms + 1 s, and the link-up work runs under one flag instead of one per access | It runs at DPC level (busy waits above), and one take bounds the wait once |
| Link state from `STATUS` (`LU`, speed, `FD`), not from a BMSR read, and `link_change` runs on a change of that state | One link state machine for both families (section 7), and the references read speed and duplex from `STATUS` too. With a forced speed `STATUS` gives the MAC's forced speed and duplex (the partner's duplex is not visible), and `LU` needs no autonegotiation. On a Q77 board `STATUS` gives the link at 1000, 100 and 10 Mbit/s full duplex and after every link drop (docs/hw/pch2.md section 11) |
| The K1 workaround (docs/hw/pch2.md section 10 item 4) goes by the link's speed in `STATUS` whenever the link is up: K1 off at 1000 and 100 Mb/s, the K1 beacon 16 µs at 10 | Both references act only when 0.26 shows link **and** autonegotiation complete, which a forced link and a link by parallel detection (the partner forced) never show, so they leave K1 on at 100 Mb/s, the state Intel's comment calls "packet drop at 1G/100". On a Q77 board (driver on auto, switch port fixed at 100 full) the 82579 links by parallel detection at 100 half with 0.26 0940 (no bit 12) and passes no traffic at all, where a duplex mismatch alone gives poor but nonzero traffic. At 1000 full by autonegotiation (0.26 1ac7) K1 is turned off and traffic flows. K1 off costs only its power saving |
| With a forced speed K1 is set by that speed before the MAC and 0.0 are forced (off at 100, the beacon at 10), and the link-up work does it again | The forced link must not come up in the drop state, and the references never touch K1 there |
| Autonegotiating, a link by parallel detection whose MAC speed or duplex differs from the PHY's forces the MAC to the PHY's speed at half duplex until link down | Neither reference compares them ("Auto Speed Detection takes care of MAC speed/duplex"). On a Q77 board the MAC shows 10 half behind a PHY at 100 half by parallel detection and no frame passes (docs/hw/pch2.md section 11) |
| `SpeedDuplex` 1-4 restrict the advertisement and keep autonegotiation on, instead of forcing speed and duplex as Intel's drivers do for a fixed speed (`e1000_phy_force_speed_duplex_*` with `autoneg` 0, while Linux's ethtool interface can do either: `autoneg on advertise` or `autoneg off speed duplex`). Forcing happens only with the hidden `ForceLink` | A forced 82579 gets no link against an autonegotiating switch port and parallel detection passes no traffic, while an autonegotiated link is what switches expect (docs/decisions.md). Applies to the 82574L family too, for one meaning of the setting |
| The registry's `DebugMdix` (1 MDI, 2 MDI-X, `hw->mdix`) sets 0.18 to manual MDI or MDI-X in both modes | A test switch: no rebuild to try the crossover on hardware, and 0 leaves the driver's choice below |
| With a forced speed (`ForceLink`) 0.18 is set to manual MDI (bits 10:9 clear, the references' `phy.mdix` 1) instead of automatic MDI/MDI-X | The references keep automatic MDI/MDI-X on this PHY when forced (Linux refuses a manual MDI setting with a forced speed), while their IGP and M88 forced paths clear auto-crossover ("requires MDI forced whenever speed and duplex are forced"). On a Q77 board a forced 100 half and 100 full with automatic MDI/MDI-X get no link on either side against an autonegotiating switch port (docs/hw/pch2.md section 8.4). Such a port does automatic MDI/MDI-X, so a fixed MDI on our side is matched by it, and MDI is right for a straight cable to a switch |
| EEE off: EMI 0x040E = 0 and the `LPI_CTRL` enables cleared (`e1000_set_eee_pchlan` with EEE disabled) in `setup_link` before the autonegotiation restart and again at each link-up | docs/hw/pch2.md section 10 item 6's recommendation (latency, docs/design.md "Latency and interrupts"). It is written before the restart so the partner never sees EEE advertised. Linux writes the advertisement after `init_hw` and FreeBSD leaves the PHY's defaults |
| Flow control off: no pause advertised, `CTRL.RFCE`/`TFCE` clear, `FCRTL`/`FCRTH` 0 (Intel: "full" on pch2). `FCTTV`, `FCRTV_PCH`, 769.27 are written as Intel writes them, and there is no flow-control resolution after link-up | As on the 82574L path (section 9): pause frames add latency and code that only real traffic tests. Open in `ROADMAP.md` |
| An implausible PHY ID (0 or 0xFFFFFFF0) after the slow-mode retry counts as "not accessible", so the LANPHYPC toggle runs | Both references count any completed read as accessible and then fail with "unknown PHY". The toggle is what brings a PHY in SMBus mode back, and it still respects the reset block |
| LANPHYPC override held 1 ms | FreeBSD's value (the ported code). Linux holds 10-20 µs. The longer pulse power-cycles at least as well |
| 100 µs after every `MDIC` transaction, a failed one included | Linux's behaviour, while FreeBSD waits only after a successful one. Harmless and safer |
| No PCI configuration read and `STRAP` write around `CTRL.RST` (FreeBSD only) | Linux does without. core/ has no PCI configuration access and the shutdown handler may make no NDIS call |
| The NVM checksum and word 0x19 bit 6 are checked and logged, never fixed. There is one try (Linux tries three times), and a bad checksum does not fail the probe | Direction 6 (never fight the management engine): the platform flash is shared with the BIOS and the ME (docs/hw/pch2.md section 6.6) |
| `GFPREG` describing no region fails the probe | A sanity check the references lack. A garbage BAR1 would otherwise read past the region |
| The jumbo workaround with "off" runs at the end of `init_hw`, not in the receive set-up | `core/` has no family hook in `e1k_rx_init`. It still precedes the driver's `RCTL` write (`e1k_set_filter`), the order docs/hw/pch2.md section 9 requires |
| Not done: the identification LED init, the PHY's half-duplex counters on page 778 (section 10 item 11) and their clearing, the `MTA` mirror into page 800 (FreeBSD), the receive addresses in the PHY (item 8), the short link check after autonegotiation, the downshift check (nothing for the 82579), the suspend and resume workarounds, LPLU, power-down at halt | Not needed for standard frames without wake-up or LED blinking. The halt leaves the PHY powered (docs/hw/pch2.md section 12), and half-duplex collision statistics come from the MAC counters |
| A PCI function reset (D3hot to D0) and a second probe when the software flag does not hold during the probe with the ME off ("Re-enable" above) | Neither reference has it: their PCI cores bring the function into D0 before the driver's probe. The re-enable that prompted it had another device inside BAR0 as its cause (section 2). Kept as a guard, never seen needed |
| `e1000_power_up_phy_copper` writes 0.0 only when its power-down bit is set | Saves a PHY write and a flag take on every set-up, and the result is the same |
| Linux's MAC register write arbiter workaround (item 10) is done, although FreeBSD's code does not have it. A lost tail write resets the adapter through `MiniportCheckForHang` instead of Linux's reset task | The ME may run on other boards, or despite being "disabled" in the BIOS (`FW_VALID` is logged at the probe). The cost is one register read per write, only with `FW_VALID` |

## 11. Host tests

`make test` builds every `core/tests/test_*.c` with all of `core/` and
`core/tests/model.c` and runs it. Each prints `name: N checks, M failures`
and exits non-zero on a failure. `E1K_TEST_VERBOSE=1` prints the log lines.

**The register model** (`model.c`, `model.h`) is an 82574L as the sequences
see it:

- registers at their reset values (`CTRL` with `SLU`, `EECD.AUTO_RD`,
  `TARC0` 0x403, `RAR0` from the NVM with `AV`),
- `CTRL.RST` self-clearing, counted, reloading the registers,
- `STATUS` composed from the model's link and `GIO_MASTER_ENABLE`
  following `CTRL.GIO_MASTER_DISABLE`,
- `MDIC` completing at once with `READY` (address ≠ 1: `ERROR`) on a PHY
  register file whose `RESET` and `ANRESTART` bits clear themselves,
- `EERD` with `DONE`,
- `ICR` read-to-clear with `INT_ASSERTED` when a cause is enabled,
  `IMS`/`IMC`/`ICS`,
- the statistics registers clear on read.

Faults:
`mdic_stuck`, `auto_rd_stuck`, `eerd_stuck`, `gio_stuck`, `rar_invalid`.
Time is virtual (`os_udelay`, `os_msleep` add to `now_us`), every register
write is traced in order with its time and every log line kept, so a test
can check the order of a sequence, its duration and its timeout messages.

**The pch2 model** (`model_pch2.c`, `model_pch2.h`) takes over the BAR0
registers it knows while `M.pch2` is set (`model_pch2_power_on`) and
implements `os_flash_*`: the software flag (a request granted when
firmware lets go, with the faults stuck set and firmware holding it until a time),
`FWSM` (read-only, `RSPCIPHY` 1 by default), the global reset (registers
to defaults, `SWFLAG` cleared, `EXTCNF_CTRL`'s gate kept, `RAR0` from NVM
bank 0) and the PHY reset with it or alone (`LAN_INIT_DONE` and `PHYRA`
latched, written 0 to clear), the LANPHYPC toggle (override low, then
released), `MDIC` at PHY address 2 for page 0 and address 1 for the port
pages behind register 31, the EMI port, 0.1 and 0.26 from the link
(autonegotiation complete only while 0.0 enables it), `STATUS` speed and
duplex from `CTRL` when `FRCSPD`/`FRCDPX` force them (else from the link,
or from `mac_speed`/`mac_full`: a MAC that disagrees with its PHY), Kumeran
registers, and the flash registers over a GbE region of two banks in
sectors 1-2 (`GFPREG` 0x00020001, with the faults `FLCERR` for n cycles,
`FLCINPROG` stuck, no descriptor). Faults of the PHY: inaccessible until a
toggle, dead, slow mode needed. Faults of the flag: `swflag_ignored`
(never sticks), `swflag_flaky` (sticks for one read, then the hardware
drops it, and accesses after that are not counted as the driver's), cleared
by a function reset unless `broken_always`. `model.c` keeps a PCI
configuration space (the 82574L's IDs and BARs, the pch2 model a Q77
board's: 8086:1502, BAR0 f7200000, BAR1 f7234000, I/O f021) with the power
management capability at 0xC8: `PMCSR` writes change the power state, and
D3hot to D0 with `No_Soft_Reset` clear resets the header (decoding off,
BARs and the interrupt line 0) and the function (the 82574L's registers,
or `model_pch2_function_reset`: the MAC as at power-on, the flag faults
gone, the PHY kept). While the pch2 function is not in D0, `EXTCNF_CTRL`,
`FEXTNVM` and `PHY_CTRL` read 0 and `EXTCNF_CTRL` takes no write (a
fault for the guards of section 10, "Re-enable", although the Q77 board's function
was in D0). With the command register's memory decoding off, BAR reads
return all ones, or `foreign_val` at BAR0 page `foreign_page` when
`foreign_on` (another device there, as at f0000000 on a Q77 board), and
`decode_off_reads` counts them. `model_pci_write` is the OS's side
(Windows assigning resources, changing the state), untraced, while the
driver's configuration writes are traced at `MODEL_PCI_TRACE` + offset. It counts what must never happen: an
`MDIC`, Kumeran or `SHRA` write without the flag, a PHY reset while `FWSM`
blocks it, a flash write or erase cycle, a page-0 register above 15
without page 0 selected.

| Test | Covers |
| --- | --- |
| `test_ring.c` | Ring arithmetic and wrap-around. Receive over five rounds of the ring in uneven batches (indices, lengths, errors, re-arming, `RDT` after each batch, `RFCTL.EXTEN` before `RDT`). Transmit filling at 255, reclaim only after `DD`, 2,000 frames with uneven completion, the status byte. The ITR values |
| `test_filter.c` | The MTA hash against ten known vectors and against its definition for all 65,536 values of the two bytes it uses. The table from a list, emptied without `MULTICAST` and refilled, the 32-address limit. `RCTL` for every filter mode and the bits that never change. `RAR0` |
| `test_82574.c` | Family selection (82574L, pch2, unknown IDs). The reset's register writes in order and its duration. Master disable stuck (logged, reset goes on). No auto-read (fails, logged with `EECD`). The address from `RAR0`, from `EERD`, `EERD` stuck, an all-zero NVM. Init (`DRV_LOAD`, `VFTA`, `RAR`, `MTA`, the fixed bits, the M88 set-up and its commit before the autonegotiation restart, `TXDCTL`). Each `SpeedDuplex` 0-5 with its exact 0.4 and 0.9, 0.0 with autonegotiation enabled and restarted after 0.9, nothing forced in `CTRL`. `ForceLink` forcing 100 full and 10 half, and ignored with 1000 full. MDIC's error bit, its 96 ms timeout and the failed init. `e1k_hw_stop`. `e1k_pci_power_up` in D0 (no write), from D3hot with new resources (D0, the function reset, the header back), with `No_Soft_Reset`, without a capability list, and `e1k_pci_pm_reset` refusing the last two. `e1k_pci_bar_check`: nothing in BAR0's 32 pages, another device at BAR0's first and last page (found, logged, no register write, decoding back on), a device reading 0 (not seen) |
| `test_link.c` | `STATUS` decoding (including the VM's 0x00080283). The state machine: up, a new speed, down, a missed up-down. `ICR` read-to-clear, `INT_ASSERTED` only with an enabled cause, `IMS`/`IMC`. Statistics summed past 32 bits, `e1k_stats_clear_hw` |
| `test_pch2.c` | Attach without register access, no BAR1. The probe and the MAC reset in docs/hw/pch2.md's order (gate, flag, ID, PHY reset pulse, ungate 10 ms later, and for the reset `PBA`, master disable, `IMC`, `RCTL`, `TCTL`, gate, flag, `CTRL.RST`, 20 ms, `FEXTNVM3`, slow mode, MSE, ungate, LPI timer, `IMC`, `KABGTXD`) and their values. The flag's two timeouts with their logs, a late grant, the double take, PHY access without the flag, unsupported pages, page and address selection. The PHY in SMBus mode (slow mode tried, LANPHYPC 1 ms + 50 ms, then the reset), dead, blocked by the ME (no toggle, no reset), needing slow mode, unknown. `FWSM` blocking (no PHY reset anywhere, init and halt). The address from `RAL0`, from bank 0, from bank 1, no valid bank, not unicast. Checksum and word 0x19 logged, never written. `FLCERR` retried, eleven times, no descriptor, a 10 s busy cycle. Init (the hardware bits, `SHRA`, 32 `MTA` registers, `TXDCTL`, `GCR`, `VET`, Kumeran, the 82577 bits, flow control off, no `FCAL`/`FCAH`/`FCT` writes, EEE advertisement 0 before the autonegotiation restart, the jumbo workaround's values) and `RCTL.SECRC` set by the last `RCTL` write after the workaround's. Each `SpeedDuplex` 0-5 with its exact 0.4 and 0.9 (0.9 written before the restart of 0.0), no `FRCSPD` write, automatic MDI/MDI-X, the advertisement in the diagnosis line. `ForceLink` forcing 100 full and 10 half, and ignored with 1000 full. Each forced setting (1-4, `ForceLink`) in FreeBSD's order (`CTRL` with `SLU` and the forcing bits cleared, Kumeran, EEE off, `CTRL` forced, then 0.0 with its exact value, no autonegotiation write, OEM-bits restart or PHY reset after it), manual MDI in 0.18 written before 0.0, K1 off (page 770 before the forced `CTRL`) at 100 and the beacon at 10 before forcing, its link seen without autonegotiation complete at the MAC's forced speed and duplex against a half-duplex partner, K1 off at 100 and the beacon at 10, `TIPG` and preamble by duplex, the link diagnosis line, with the flag busy (no PHY access), a reset while up forced again, back to autonegotiation with automatic MDI/MDI-X. Parallel detection with the MAC at 10 half behind a PHY at 100 (the MAC forced to 100 half, the work by 100, no change at the next check, freed at link down, then 1000 by autonegotiation untouched), the MAC at 100 full (forced half), a reset while forced, MAC and PHY agreeing, autonegotiation complete and a forced `SpeedDuplex` (nothing touched), `SpeedDuplex` 3 without `ForceLink` (the MAC follows as with 0). `DebugMdix` MDI and MDI-X with autonegotiation and forced, the default (automatic with 0 and with 4, MDI with 4 and `ForceLink`). The 32-register hash. Link-up at 1000, 100, 10 half (K1, beacon, `TIPG`, EMI 0x3412, preamble, LPI), parallel detection (0.26 without autonegotiation complete) at 100 half (K1 off, the `I` line), 1000 and 10 half (beacon), down, a reset while up, the flag busy at link-up (12 ms, pending, done 2 s later), a PHY error not retried. A reset while the ME blocks the PHY reset with the link up at 10 half (`TIPG.IPGT` 0xFF again at the next link check). Halt. The software LCD configuration and OEM bits from the NVM, an entry on page 800 skipped. The register write arbiter: no poll without `FW_VALID`, every write after `PCIM2PCI` clears with it (none while set, link-up work included), 100 ms and one warning when it stays set, a lost `TDT` write read back (`TCTL.EN` off, `tail_error`, cleared by the reset). Re-enable: what the halt leaves, Windows' D3hot with new resources as the model has it (`EXTCNF_CTRL` and `FEXTNVM` 0), `e1k_pci_power_up` before any register access (D0, 10 ms, the header restored, the command register last) and then a second instance whose flag holds, PHY answers and link-up work runs at once. The same without the power-up recovered by the probe's function reset. A flag the hardware drops while held (the log's "released unexpectedly") recovered, a fault the function reset does not clear (one try, logged), `No_Soft_Reset` (no try), the ME running (no try). A re-enable onto f0000000 with a device in BAR0's first page (found before any register write, BAR1 clean). A PHY found powered down powered up by the link set-up |
