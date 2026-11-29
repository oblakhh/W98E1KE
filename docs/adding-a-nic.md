# Adding a NIC of the e1000e line

W98E1KE drives two families: the 82574L (as QEMU emulates it) and pch2
(the 82579 on the 6 and 7 Series PCH). This is the checklist for a
further family, such as pchlan (82577/82578 on the 5 Series), pch_lpt
(I217/I218) or pch_spt and later (I219). The shared parts are described
in [core/design.md](../core/design.md), the hardware of the two existing
families in [docs/hw/](hw/README.md).

## 1. Read before writing

- Fetch the pinned references (`tools/gen/fetch-refs.sh`, pins in
  [hw/README.md](hw/README.md)). FreeBSD's copy of Intel's shared code
  (BSD-3-Clause) may be ported and keeps Intel's notice. Linux `e1000e`
  is read for behaviour and errata and never copied
  ([CONTRIBUTING.md](../CONTRIBUTING.md)).
- Find the family's MAC type and device IDs in FreeBSD's `e1000_hw.h`
  and `e1000_api.c` `e1000_set_mac_type`, and in Linux's `netdev.c`
  `e1000_pci_tbl`. Every PCH family lives in `e1000_ich8lan.c`
  (`ich8lan.c` in Linux), where each step is guarded by the MAC type.
- Write the family's reference as a new numbered file in `docs/hw/` in
  the form of [hw/pch2.md](hw/pch2.md): each step with its source
  function, the differences between Linux and FreeBSD marked, and the
  values read on hardware named as such. Code cites it by section.

## 2. What is shared and what is per family

Shared by every e1000e part, and already in `core/`: the descriptor
formats and rings (`desc.h`, `rxtx.c`), the receive filter with `RAR0`
and the `MTA` hash (`filter.c`), the link state machine from `STATUS`
(`link.c`), the interrupt registers and `ITR` (`hw.c`), `MDIC`, the
statistics, the PCI power state and BAR check (`pci.c`), and all of
`ndis/`.

Per family, behind `struct e1k_hw_ops` (`core/e1k.h`, tables declared in
`core/hw/hw.h`): `reset`, `read_mac_addr`, `init_hw`, `setup_link`,
`link_change`, `release`. The caller's bring-up order is fixed
(core/design.md section 3): reset, MAC address, init, receive ring,
transmit ring, filter (the `RCTL` write comes last), interrupt enable.

What in `core/hw/pch2*.c` carries over to another PCH family, because
Intel's code shares it across `ich8lan`:

- The software flag (`EXTCNF_CTRL.SWFLAG`), `FWSM` and the reset block,
  the PHY configuration gate, `get_cfg_done` (pch2.md section 3 and 5).
- HV paged PHY access, EMI, Kumeran, MDIO slow mode (section 4).
- The power-on flow with the LANPHYPC toggle (section 5).
- The software LCD configuration and OEM bits after a PHY reset (5.7).
- The NVM through the flash registers, before pch_spt (section 6).
- The MAC reset and init skeleton (sections 7 and 8), the halt
  (section 12), the write arbiter workaround's place in `e1k_wr32`.

What is pch2 only: the workarounds of pch2.md section 10 (MSE
threshold, LPI timer, K1 by link speed with the 16 µs beacon, `IPGT` and
EMI at 10 half, the jumbo workaround "off"), `SHRA[0-3]`, the 26 K
`PBA`, EEE through EMI 0x040E.

## 3. Differences already known

From the reference reading for pch2 (pch2.md sections 2, 5, 8 and 10,
item 12). Each needs its own reading before code.

| Family | Differs from pch2 in |
| --- | --- |
| pchlan (82577, 82578) | No `SHRA`. Flow control defaults to receive pause only. The K1 gigabit workaround and the link stall fix. The 82577/82578 IPG and jumbo fixes, `CRC_OFFSET`. The 100 µs pause after each `MDIC` transaction is pch2's alone. EEE does not exist |
| pch_lpt (I217, I218) | ULP must be disabled first (`e1000_disable_ulp_lpt_lp`). SMBus mode is forced off before the LANPHYPC toggle, and after it `CTRL_EXT.LPCD` is polled instead of the 50 ms wait. The PHY's accessibility is checked again after the toggle. `FWSM.WLOCK_MAC` tells how many `SHRA` the ME locked. Its own link set-up (`e1000_setup_copper_link_pch_lpt`), the PLL clock gate, LTR/OBFF, `FEXTNVM6` K1-off, the ECC cause (`ICR` bit 22) |
| pch_spt and later (I219) | BAR1 is no flash window: the NVM is reached through BAR0, with 32-bit flash cycles. The receive descriptor ring flush before a reset. Everything of pch_lpt |
| a real 82574L | The existing 82574L path serves QEMU: the PHY reset, the errata (`GCR` bit 27, ASPM, the PHY hang check) are not applied (hw/82574.md section 4) |

## 4. Touch points

1. `core/regs.h`: the device IDs, and registers or bits the family adds.
2. `core/e1k.h`: a value in `enum e1k_family`, and the family's own
   state in `struct e1k_hw` if it needs one (as `struct e1k_pch2`).
3. `core/hw.c`: `e1k_hw_attach` maps the device ID to the family and its
   table and sets `mta_regs`, `e1k_family_name` names it, and
   `e1k_hw_link_diag` picks the family's diagnosis.
4. `core/hw/`: the family's file with its `e1k_hw_ops` table, declared
   in `core/hw/hw.h`. A PCH family should reuse `pch2_phy.c` and
   `pch2_nvm.c` through `pch2.h` rather than copy them. Split what is
   shared from what is pch2's when the second PCH family arrives.
5. Ring set-up has no per-family hook: `e1k_rx_init` and `e1k_tx_init`
   write the same values for all. pch2 does its jumbo workaround at the
   end of `init_hw` for that reason. A family that needs other `TIPG`,
   `TXDCTL` or `RFCTL` values needs a hook there first.
6. `ndis/init.c`: BAR1 is mapped only for `E1K_FAMILY_PCH2`. A family
   with flash registers in BAR1 joins that test, and pch_spt must not.
   The four static lost-DPC timer slots limit the adapters to four.
7. `install/W98E1KE.INF`: a models line, an install section, the
   `Ndi\DeviceID` value and a device description per PCI ID
   ([windows98-ndis.md](windows98-ndis.md), "The INF").
8. `tools/linux/hwdump.py`: `PCH2_IDS` decides which devices the
   reference dump reads, and its register list is pch2's.
9. `README.md`, `install/README.md` and `RELEASE-NOTES.md` name the
   supported devices.

## 5. Rules that bind a new family

- Every hardware wait has a timeout and logs it with the register value
  (design direction 7). Waits at DPC level are busy waits and must stay
  short (core/design.md section 10, "Busy waits").
- Never fight the ME: respect the reset block, take the software flag
  for every PHY access, never write the NVM.
- No FPU, no C library, every variable initialised (`core/README.md`).
- Deviations from the references go into the family's section of
  core/design.md with their reason.

## 6. Host model and tests

`core/tests/model.c` is the host's `os.h`. `model_pch2.c` adds the pch2
registers behind `M.pch2`: the software flag with its faults, `FWSM`,
the PHY by page, the flash with two banks, LANPHYPC, power states. It
counts what must never happen (a PHY access without the flag, a PHY
reset while blocked, a flash write). A new family gets its model beside
it and a `tests/test_<family>.c` that checks, as `test_pch2.c` does: the
probe and reset writes in the reference's order, every timeout with its
log line, the MAC address paths, each `SpeedDuplex` value, link-up work
per speed, halt and a second start. `make test` picks the file up by
its name.

## 7. On hardware

The VM proves nothing below `core/hw/` for a new family. On a real
board, in this order ([testing.md](testing.md), "A real PC"):

1. The reference dump under Linux (`tools/linux/hwdump.sh`) before the
   driver ever runs: IDs, BARs, `FWSM`, the PHY registers.
2. The first start with the log read through `E1KLOG.EXE`: the probe
   lines, the PHY ID, the MAC address, the link line.
3. The network suite on a LAN, then link drops, each speed, warm and
   cold boots, disable and enable, a forced reset.
4. The values that differ from the reference reading go into the
   family's `docs/hw/` file, and the result into testing.md,
   "Verification status".
