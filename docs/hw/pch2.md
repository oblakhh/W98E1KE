# The 82579 and the PCH LAN controller (pch2)

What the references do to bring up, run and stop the Intel 82579 PHY
with the MAC of the 6 and 7 Series PCH (Intel's family name `pch2lan`,
MAC type `e1000_pch2lan`): identification, ownership, PHY power-on, the NVM
in the platform's flash, reset, link setup, the 82579 workarounds, link
changes, shutdown and interrupts. It is the specification `core/hw/pch2.c`
is ported against, and code cites it as "docs/hw/pch2.md section
N". There are two sources, both at the pins in `docs/hw/README.md`. The
first is FreeBSD's copy of Intel's BSD-licensed shared code, cited as
"FreeBSD `function`" (file `sys/dev/e1000/e1000_ich8lan.c` unless
another file is named). The second is Linux `e1000e`, read for
behaviour only and never copied (CONTRIBUTING.md), cited as "Linux
`function`" (file `drivers/net/ethernet/intel/e1000e/ich8lan.c` unless
another file is named). "Both" means the two do the same, and a function cited with no
source at all is Intel's shared code, which both carry. Where nothing is
said they do the same, and the differences are marked **Linux and FreeBSD
differ**. Text marked **Recommendation** is this project's reading, not a
reference fact. Values marked "on a Q77 board" are read on one Intel Q77
board with the ME disabled (an 82579LM). Open work is in `ROADMAP.md`.

For the 82579 the two references differ in five places: the LANPHYPC
pulse (10 µs in Linux, 1 ms in FreeBSD), FreeBSD's configuration-space
read around the MAC reset, Linux skipping flow control when the PHY reset
is blocked, the EEE default, and Linux's write arbiter workaround.

The sections are numbered and never renumbered.

Contents:

1. [Conventions](#1-conventions)
2. [Identification, BARs and the init functions](#2-identification-bars-and-the-init-functions)
3. [Ownership: the software flag, FWSM and the ME](#3-ownership-the-software-flag-fwsm-and-the-me)
4. [PHY register access](#4-phy-register-access)
5. [PHY power-on and accessibility](#5-phy-power-on-and-accessibility)
6. [The NVM in the platform flash](#6-the-nvm-in-the-platform-flash)
7. [MAC reset](#7-mac-reset)
8. [Hardware init, link setup and flow control](#8-hardware-init-link-setup-and-flow-control)
9. [Receive and transmit unit settings](#9-receive-and-transmit-unit-settings)
10. [The 82579 workarounds](#10-the-82579-workarounds)
11. [Link change](#11-link-change)
12. [Shutdown, halt and a warm reboot](#12-shutdown-halt-and-a-warm-reboot)
13. [Interrupts and INTx sharing](#13-interrupts-and-intx-sharing)
14. [What the 82574L does not have](#14-what-the-82574l-does-not-have)
15. [Register reference](#15-register-reference)

## 1. Conventions

- MAC registers are offsets into BAR0, flash registers are offsets into
  BAR1. Bit numbers count from 0.
- PHY registers are written "page.register" (decimal), e.g. 769.17. Page
  0 registers 0-15 are the IEEE ones (BMCR 0.0, BMSR 0.1, ID 0.2/0.3,
  advertisement 0.4, partner 0.5, 1000BASE-T control 0.9).
- "EMI 0xNNNN" is a register of the 82579's extended management
  interface, reached indirectly (section 4.4). "Kumeran 0xN" is a
  register of the MAC-PHY interconnect, reached through `KMRNCTRLSTA`
  (section 4.5).
- "SW flag" is `EXTCNF_CTRL.SWFLAG` (section 3.1). Steps marked
  "(flag)" run with it held.
- Times are the references' delays, and "up to" is a polling timeout.

## 2. Identification, BARs and the init functions

**Device IDs.** The vendor is 0x8086. 0x1502 is the 82579LM
(AMT-capable) and 0x1503 the 82579V. Both map to
`e1000_pch2lan` (FreeBSD `e1000_hw.h` `E1000_DEV_ID_PCH2_LV_LM`/`_V`,
`e1000_api.c` `e1000_set_mac_type`, and Linux's
`netdev.c` `e1000_pci_tbl`, board `board_pch2lan`). The
controller is PCI function 00:19.0 of the PCH.

**BARs.** BAR0: the MAC registers (memory, 128 KiB). BAR1: the flash
register window through which the NVM is read (memory, small, and the
references map whatever size the BAR has). BAR2: I/O window (not used by
either reference). Linux maps BAR1 only when the flag
`FLAG_HAS_FLASH` is set and the part is older than SPT (`netdev.c`
`e1000_probe`). FreeBSD maps BAR1 for ich8 to pch_lpt (`if_em.c`
`em_if_attach_pre`, `EM_BAR_TYPE_FLASH`). The sizes are the PCH
datasheet's. On a Q77 board Windows 98 SE reports and the driver maps
all three: BAR0 with 128 KiB, BAR1 with 4 KiB and an I/O range of 32
bytes. The PCI command register reads 0007 at `MiniportInitialize` (I/O,
memory and bus mastering already on), status 0010, class 02000004.

**The init functions** (FreeBSD `e1000_init_function_pointers_ich8lan`
via `e1000_setup_init_funcs`, Linux's
`e1000_get_variants_ich8lan`), in
this order:

1. `e1000_init_mac_params_ich8lan`: copper media, 32 `MTA` registers,
   `rar_entry_count` 5 for pch2 (`RAR[0]` plus `SHRA[0-3]`, because
   `RAR[1-6]` belong to the ME), `rar_set` = `e1000_rar_set_pch2lan`,
   FWSM present, adaptive IFS on, LED functions of the pch family.
   **FreeBSD** also selects `e1000_update_mc_addr_list_pch2lan`, which
   mirrors the `MTA` into the PHY's wake-up page 800 (it only matters
   for wake-up, and Linux does that only when arming
   wake-up).
2. `e1000_init_nvm_params_ich8lan`: NVM type "flash, software
   sequenced". It reads `GFPREG` from BAR1 to find the GbE region and the
   bank size (section 6) and fails if BAR1 is not mapped. Shadow RAM of
   2048 words (writes are buffered there, and we never write).
3. `e1000_init_phy_params_pchlan`: PHY address 1, PHY reset delay
   100 µs, HV register access functions (section 4), then the PHY
   power-on flow `e1000_init_phy_workarounds_pchlan` (section 5), then
   the PHY ID (section 5.6). For PHY type `e1000_phy_82579` the
   82577-family helpers are used (polarity, cable length, `get_info`
   from 0.26, `commit` = BMCR software reset).

Then Linux's `e1000_get_variants_ich8lan` clears jumbo support unless
`CTRL_EXT.LSECCK` (bit 12) is set, and sets `FLAG2_PCIM2PCI_ARBITER_WA`
when `FWSM.FW_VALID` is set (section 10, item 10). The pch2 entry
(`e1000_pch2_info`) gives `pba` 26 (KiB of receive buffer), flags
`FLAG_IS_ICH`, `FLAG_HAS_AMT`, `FLAG_HAS_CTRLEXT_ON_LOAD`,
`FLAG_HAS_FLASH`, `FLAG_APME_IN_WUC`, and `FLAG2_HAS_PHY_STATS`,
`FLAG2_HAS_EEE`. It has neither `FLAG2_DMA_BURST` nor
`FLAG2_CHECK_PHY_HANG` (those are 82571-family flags).

**Probe order after the params** (FreeBSD `if_em.c` `em_if_attach_pre`,
Linux's `netdev.c` `e1000_probe`):

1. Log whether `check_reset_block` reports a block.
2. `reset_hw` (section 7).
3. Validate the NVM checksum (Linux tries three times).
4. Read the MAC address from `RAL0`/`RAH0` (section 6.5).
5. Linux then runs `e1000e_reset` (section 8), which
   resets again.

*Implemented in* `core/hw.c` `e1k_hw_attach` (IDs), `core/hw/pch2.c`
`e1k_pch2_attach` and `pch2_probe` (the probe, run by the first reset),
and `ndis/init.c` (BAR1 found by configuration register 0x14 and
mapped). See core/design.md section 10.

## 3. Ownership: the software flag, FWSM and the ME

### 3.1 The software flag

`EXTCNF_CTRL` (0xF00) bit 5 `SWFLAG` arbitrates the PHY, the Kumeran
interface and some MAC registers between the driver, the ME and the
hardware (both references' `e1000_acquire_swflag_ich8lan`):

1. Poll until `SWFLAG` reads 0: up to 100 tries 1 ms apart
   (`PHY_CFG_TIMEOUT`). Timeout: "already locked", fail.
2. Write `EXTCNF_CTRL` with `SWFLAG` set.
3. Poll until `SWFLAG` reads 1: up to 1000 tries 1 ms apart
   (`SW_FLAG_TIMEOUT`). Timeout: log `FWSM` and `EXTCNF_CTRL`, clear
   `SWFLAG`, fail ("FW or HW has it").

Release (`e1000_release_swflag_ich8lan`): read `EXTCNF_CTRL`. If `SWFLAG`
is set clear it, otherwise log "released unexpectedly".

**Linux and FreeBSD differ** only in the software lock around it: Linux
takes a driver-wide bit (`__E1000_ACCESS_SHARED_RESOURCE`)
first and fails on contention, and FreeBSD asserts its context lock. The
NVM "acquire" of the pch family takes **no** hardware flag in either:
Linux takes a mutex, FreeBSD nothing
(`e1000_acquire_nvm_ich8lan`). Flash reads are arbitrated by the flash
controller itself (section 6.3).

The flag is held across: every PHY register access (the `_locked`
variants assume it), Kumeran accesses, `SHRA` writes, `e1000_reset_hw_ich8lan`
(taken before `CTRL.RST`, cleared by the reset itself, section 7), and the
multi-register PHY sequences (EEE, LCD configuration, OEM bits, K1).

*Implemented in* `core/hw/pch2.c` `pch2_swflag_get`, `pch2_swflag_put`,
with a short wait for the link-up work (core/design.md section 10, "Busy
waits").

### 3.2 FWSM

`FWSM` (0x5B54), read-only for the host:

| Bits | Name | Meaning for the driver |
| --- | --- | --- |
| 3:1 | mode | 2 = iAMT (`e1000_check_mng_mode_pchlan`: iAMT if `FW_VALID` and the mode field has bit 1 set) |
| 6 | `RSPCIPHY` | 1: the host may reset the PHY. 0: PHY reset blocked by the ME |
| 9:7 | `WLOCK_MAC` | how many `SHRA` the ME has locked (pch_lpt and later use it) |
| 15 | `FW_VALID` | the ME firmware runs and has set a valid mode |
| 24 | `PCIM2PCI` | the ME is accessing MAC registers right now |

### 3.3 Reset block

`e1000_check_reset_block_ich8lan` (both): read `FWSM`. While
`RSPCIPHY` is 0, wait 10 ms and read again, up to 30 times (300 ms).
The reset is blocked if the bit is still 0. Every PHY reset, the LANPHYPC toggle, the "restart
autonegotiation" bit of the OEM bits and the whole copper setup check it
first. A blocked check costs 300 ms each time.

*Implemented in* `core/hw/pch2.c` `pch2_reset_blocked` (logs `FWSM` when
blocked).

### 3.4 ME present or disabled

The code branches on `FWSM.FW_VALID` ("managed" vs "non-managed" 82579):

| Where | ME present (`FW_VALID` 1) | ME absent or disabled (`FW_VALID` 0) |
| --- | --- | --- |
| Automatic PHY configuration gate (section 5.3) | set by `init_phy_workarounds`, left to the ME | set around every PHY reset, cleared by the driver 10 ms after |
| LANPHYPC toggle (section 5.2) | done on pch2 if the PHY is inaccessible and the reset is not blocked | same |
| MAC register write arbiter erratum (section 10, item 10) | Linux polls `FWSM.PCIM2PCI` before each write | not needed |
| `SHRA[0-3]` | may be locked by the ME (Linux logs "might be locked") | free |
| DRV_LOAD (`CTRL_EXT` bit 28) | tells the ME the host driver runs | harmless |

With the ME disabled every path above takes its "non-managed" branch.
On a Q77 board with the ME disabled `FWSM` reads 60000040 at every
driver start: `FW_VALID` 0, mode 0, `RSPCIPHY` 1 (the PHY may be
reset), `PCIM2PCI` 0, bits 30:29 set. Beside it `EXTCNF_CTRL` reads
00280008, `CTRL_EXT` 01481000 and `PHY_CTRL` 0004000c, and no "blocked"
line ever appears. The managed branches have run only against the host
model.

## 4. PHY register access

### 4.1 MDIC

`MDIC` (0x20) works as on every e1000 (FreeBSD `e1000_phy.c`
`e1000_read_phy_reg_mdic`/`e1000_write_phy_reg_mdic`, and their
counterparts in Linux). Write the data (for a write), the
register (bits 20:16, only 0-31), the PHY address (bits 25:21) and the
opcode (bits 27:26, 01 write, 10 read). Poll `READY` (bit 28) every
50 µs, up to 1920 polls (96 ms). Fail on timeout, on `ERROR` (bit 30),
or when the register field read back differs from the one requested.
**On pch2 both wait another 100 µs after every transaction**
("to avoid reading duplicate data in the next one"). **Linux and FreeBSD
differ:** Linux can retry a failed transaction (only
enabled for pch_mtp and pch_ptp) and also waits the 100 µs after a
failed one.

*Implemented in* `core/hw.c` `e1k_phy_read`/`e1k_phy_write` with the 100
µs pause of `core/hw/pch2_phy.c` (after failed transactions too, as Linux
does).

### 4.2 Pages and PHY addresses ("HV" access)

The 82579 registers are addressed as (page, register) and encoded by the
references as `BM_PHY_REG(page, reg)` (both references'
`__e1000_read_phy_reg_hv`/`__e1000_write_phy_reg_hv`, `e1000_phy.c`):

1. PHY address: 1 for pages 768 and up, 2 for every page below, page 0
   (the IEEE registers) included (`e1000_get_phy_addr_for_hv_page`
   returns 2 unless the page is 768 or higher). The page select of step
   4 always goes to PHY address 1.
2. Page 800 (wake-up registers): the special procedure of 4.3.
3. Pages 1-767: "debug registers" through an address/data port at PHY
   address 2 (`e1000_access_phy_debug_regs_hv`). No driver step of this
   document uses them.
4. Otherwise: page 768 is treated as page 0. If the register number is
   above 15, select the page first by writing `page << 5` to register 31
   (0x1F, `IGP01E1000_PHY_PAGE_SELECT`) at PHY address 1
   (`e1000_set_page_igp`), and registers 0-15 need no page write. Then the
   `MDIC` access to `reg & 31` at the page's PHY address.

The non-locked variants take and release the SW flag around each access.
The `_locked` ones assume it is held, and the `_page` ones also assume
the page is already set.

*Implemented in* `core/hw/pch2_phy.c` `hv_page`, `pch2_phy_rd(_locked)`,
`pch2_phy_wr(_locked)`. Pages 800 and 1-767 are refused (not needed
without wake-up).

### 4.3 The wake-up page 800

`e1000_enable_phy_wakeup_reg_access_bm` / `..._disable_...` /
`e1000_access_phy_wakeup_reg_bm` (`e1000_phy.c`, both):

1. Select page 769, read 769.17 and save it.
2. Write it back with bit 2 (wake-up access enable) set and bits 4 (host
   wake-up) and 5 (ME wake-up) clear.
3. Select page 800.
4. Write the register number to register 17 (address opcode 0x11), then
   read or write register 18 (data opcode 0x12).
5. Finally select page 769 and restore the saved 769.17.

Used for the PHY's copies of the receive
addresses (`BM_RAR_*`, 800.16 and up) and the `MTA` (800.128 and up).

*Not implemented*: nothing the driver does needs it (core/design.md
section 10).

### 4.4 EMI registers

`__e1000_access_emi_reg_locked` (both): write the EMI address to 0.16
(`I82579_EMI_ADDR`), then read or write 0.17 (`I82579_EMI_DATA`), with
the SW flag held. The EMI registers the references use on the 82579 are listed in
section 15.3.

*Implemented in* `core/hw/pch2_phy.c` `pch2_emi_rd_locked`,
`pch2_emi_wr_locked`.

### 4.5 Kumeran registers

`KMRNCTRLSTA` (0x34) (`e1000_phy.c` `__e1000_read_kmrn_reg` /
`__e1000_write_kmrn_reg`, both). To read, write `(offset << 16) & 0x1F0000`
with bit 21 (`REN`) set, flush, wait 2 µs, and read the low 16 bits. To
write, write `(offset << 16) | data`, flush, and wait 2 µs. The SW flag
is held.

*Implemented in* `core/hw/pch2_phy.c` `pch2_kmrn_*`.

### 4.6 MDIO slow mode

`e1000_set_mdio_slow_mode_hv` (both): set bit 10 of 769.16
(`HV_KMRN_MODE_CTRL`). The 82579 workarounds set it after every PHY reset
before any other access (section 10, item 1), and the PHY ID read
retries in slow mode (section 5.6).

*Implemented in* `core/hw/pch2_phy.c` `pch2_set_mdio_slow_mode`.

## 5. PHY power-on and accessibility

### 5.1 The flow

Both references' `e1000_init_phy_workarounds_pchlan`, run once at probe
from `init_phy_params_pchlan` and again on resume
(`e1000_resume_workarounds_pchlan`). For pch2:

1. Read `FWSM` once (used at the end).
2. Gate the automatic PHY configuration: `EXTCNF_CTRL.GATE_PHY_CFG` (bit
   7) = 1 (`e1000_gate_hw_phy_config_ich8lan`).
3. Disable ULP: `e1000_disable_ulp_lpt_lp` returns at once for anything
   older than pch_lpt. **ULP does not exist on pch2.**
4. Take the SW flag (failure: skip to step 8).
5. If the PHY is accessible (5.4), go to step 7.
6. Not accessible: if `check_reset_block` reports a block, give up with
   a PHY error ("LANPHYPC toggle blocked by ME"). Otherwise toggle
   LANPHYPC (5.2). On pch2 the result is not checked again here (pch_lpt
   and later re-check and also clear `CTRL_EXT.FORCE_SMBUS`, and that bit
   and the SMBus forcing before the toggle are lpt+ only).
7. Release the SW flag. If no error: if `check_reset_block` reports a
   block, log "reset blocked by ME" and go to step 8. Otherwise reset the
   PHY with the generic PHY reset (5.5), then check the block once more
   and log if the ME took the PHY after the reset.
8. If the part is pch2 and `FW_VALID` was 0 in step 1: wait 10 ms and
   ungate (`GATE_PHY_CFG` = 0).

**Linux and FreeBSD differ:** Linux disables its MDIC retry mechanism during
steps 5-6 (relevant only where it is enabled, pch_mtp and later) and runs
K1 parameter changes for pch_mtp and later. Neither applies to pch2.

*Implemented in* `core/hw/pch2_phy.c` `pch2_init_phy_workarounds`, from
the probe.

### 5.2 The LANPHYPC toggle

`e1000_toggle_lanphypc_pch_lpt` (both, used for pch2 despite the name).
It power-cycles the PHY and returns the MAC-PHY link from SMBus to
PCIe-like mode:

1. `FEXTNVM3` (0x3C): set the PHY configuration counter (bits 27:26) to
   50 ms (value 0x08000000 in that field).
2. `CTRL`: set `LANPHYPC_OVERRIDE` (bit 16), clear `LANPHYPC_VALUE`
   (bit 17), then flush.
3. Wait. **Linux and FreeBSD differ:** Linux waits
   10-20 µs, FreeBSD 1 ms.
4. `CTRL`: clear `LANPHYPC_OVERRIDE`, then flush.
5. pch2: wait 50 ms. (pch_lpt and later instead poll `CTRL_EXT.LPCD` up
   to 20 × 5 ms, then wait 30 ms.)

*Implemented in* `core/hw/pch2_phy.c` `toggle_lanphypc`, holding the
override 1 ms (FreeBSD).

### 5.3 The automatic PHY configuration gate

On power-up and after a PHY reset the hardware configures the PHY ("LCD")
from the NVM by itself. On the 82579 the references gate that
(`EXTCNF_CTRL.GATE_PHY_CFG`, bit 7) and do the configuration in software
instead (`e1000_sw_lcd_config_ich8lan`, 5.7). Gate points on a
non-managed 82579: step 2 of 5.1, before every PHY reset
(`e1000_phy_hw_reset_ich8lan`), and before a MAC reset that includes the
PHY (`e1000_reset_hw_ich8lan`). Ungate: step 8 of 5.1 and the end of
`e1000_post_phy_reset_ich8lan`, each 10 ms after the reset work.

*Implemented in* `core/hw/pch2.c` `pch2_gate_phy_cfg`, at the gate points
listed.

### 5.4 Is the PHY accessible?

`e1000_phy_is_accessible_pchlan` (both), SW flag held:

1. Up to two tries: read 0.2 and 0.3 (`_locked`). A failed read or
   0xFFFF counts as failure. The ID is `(0.2 << 16) | (0.3 & 0xFFF0)`,
   and the low 4 bits of 0.3 are the revision.
2. If an ID was known before (resume), it must match. If none was known
   and one was read, store it: accessible.
3. Otherwise, for anything older than pch_lpt: release the SW flag, set
   MDIO slow mode (4.6), read the ID again with the generic ID read,
   take the flag back. Accessible if that succeeded.

*Implemented in* `core/hw/pch2_phy.c` `phy_accessible`. An implausible ID
after the slow-mode retry counts as not accessible (a deviation,
core/design.md section 10).

On a Q77 board the PHY answers at the first read at every driver start,
after warm restarts of Windows and after cold boots: ID 01540090, no
`MDIC` error, no LANPHYPC toggle. The toggle path has run only against
the host model.

### 5.5 PHY reset

Generic part (`e1000_phy_hw_reset_generic`, `e1000_phy.c`): if
`check_reset_block` reports a block, return success without resetting.
Otherwise take the SW flag, `CTRL |= PHY_RST` (bit 31), flush, wait
100 µs (pch `reset_delay_us`), restore `CTRL`, flush, wait 150 µs, and
release the flag. Then comes `get_cfg_done`:

`e1000_get_cfg_done_ich8lan` (both): wait 10 ms
(`e1000_get_cfg_done_generic`). Poll `STATUS.LAN_INIT_DONE` (bit 9)
every 100 µs up to 1500 times (150 ms, and on timeout log only), then
clear it by writing `STATUS` with the bit clear. If `STATUS.PHYRA`
(bit 10) is set clear it the same way, else log. Finally run the NVM
bank detection (6.2) and return a configuration error if no bank is
valid.

pch-specific wrapper (`e1000_phy_hw_reset_ich8lan`, both): on a
non-managed 82579 gate first (5.3), then do the generic reset, then
`e1000_post_phy_reset_ich8lan` (5.7). The probe flow 5.1 uses only the
generic reset, because the PHY type is not known yet. The post-reset
steps then come with the first MAC reset (section 7).

*Implemented in* `core/hw/pch2_phy.c` `pch2_phy_hw_reset_generic`,
`core/hw/pch2.c` `pch2_get_cfg_done`. The pch-specific wrapper is not
needed: the MAC reset of section 7 resets the PHY with it.

### 5.6 The PHY ID

After 5.1, `init_phy_params_pchlan` (both): if the ID is still unknown,
for pch2 set MDIO slow mode and read the ID (`e1000_get_phy_id`: two
tries, 20 µs between the two halves, valid unless 0 or 0xFFFFFFF0). The
82579's ID is **0x01540090** (`I82579_E_PHY_ID`, with the revision
masked), and `e1000_get_phy_type_from_id` maps it to `e1000_phy_82579`. Any
other ID is "unknown PHY" and fails probe.

*Implemented in* `core/hw/pch2_phy.c` `pch2_get_phy_id`, checked in
`pch2_probe`.

### 5.7 After every PHY reset

`e1000_post_phy_reset_ich8lan` (both):

1. If `check_reset_block` reports a block: return (nothing done).
2. Wait 10 ms.
3. pch2: `e1000_lv_phy_workarounds_ich8lan` (section 10, items 1-2).
4. Clear the host wake-up bit 4 of 769.17 (`BM_PORT_GEN_CFG`).
5. `e1000_sw_lcd_config_ich8lan`, (flag): only if `FEXTNVM` (0x28) bit 27
   (`SW_CONFIG_ICH8M`) is set. Then: write the SMBus address (from
   `STRAP` bits 23:17, plus "PEC enable" and "valid") to 768.26
   (`e1000_write_smbus_addr`) and `LEDCTL` to 768.30. If
   `EXTCNF_SIZE` (0xF08) bits 23:16 give a non-zero length, read that
   many (data, address) word pairs from the NVM at the dword pointer in
   `EXTCNF_CTRL` bits 27:16 and write each to the PHY. An address of 31
   sets the page for the following writes.
6. `e1000_oem_bits_config_ich8lan(d0 = true)`, (flag): only if `FEXTNVM`
   bit 27 is set. Copy `PHY_CTRL` (0xF10) bit 6 (`GBE_DISABLE`) and bit 1
   (`D0A_LPLU`) into 768.25 (`HV_OEM_BITS`) bit 6 and bit 2, and set
   bit 10 (restart autonegotiation) unless the reset is blocked.
7. pch2: if `FW_VALID` is 0, wait 10 ms and ungate (5.3). Then (flag)
   write EMI 0x4805 (`I82579_LPI_UPDATE_TIMER`) = 0x1387 (200 µs).

*Implemented in* `core/hw/pch2_phy.c` `pch2_post_phy_reset`,
`sw_lcd_config` (the SMBus address and LEDs only when `EXTCNF_SIZE` has a
region, as the code does), `oem_bits_d0`.

On a Q77 board `FEXTNVM` reads 08430b40 (bit 27 set: the software
configures the PHY) and the extended configuration region has 50
entries at word 0x50 (`EXTCNF_CTRL` pointer 0x28). The driver writes
them after each of the two MAC resets of its start, without an entry on
an unsupported page. At the driver's first start after the BIOS `STATUS`
reads 40080683: `LAN_INIT_DONE` (bit 9) and `PHYRA` (bit 10) are still
set, with the link up at 1000 full. Once the driver has cleared them it
reads 40080083.

## 6. The NVM in the platform flash

### 6.1 The GbE region and the banks

`e1000_init_nvm_params_ich8lan` (both, pre-SPT branch): `GFPREG` (BAR1 +
0x00, 32 bits): bits 12:0 the first 4 KiB sector of the GbE region, bits
28:16 its last sector. Region base (bytes) = first × 4096, and region
size = (last + 1 − first) × 4096. It holds two banks, so the bank size
in words is size / 2 / 2.

*Implemented in* `core/hw/pch2_nvm.c` `pch2_nvm_init` (a `GFPREG` with no
region fails).

On a Q77 board `GFPREG` reads 00020001: the GbE region is sectors 1 to 2,
at byte 0x1000, 8 KiB, 2048 words a bank.

### 6.2 Valid bank detection

`e1000_valid_nvm_bank_detect_ich8lan` (both, pch2 takes the `default`
branch): read the byte at word 0x13, high byte (byte offset 0x27), of bank
0, where bits 7:6 = 10b means valid. Otherwise the same byte at bank 1
(offset + bank size in bytes). Neither: "no valid NVM bank", error. The
reader (6.4) falls back to bank 0 on that error, and `get_cfg_done`
returns it as a configuration error.

*Implemented in* `core/hw/pch2_nvm.c` `pch2_nvm_bank`.

### 6.3 One flash read cycle

Hardware sequencing through BAR1 (`e1000_read_flash_data_ich8lan`,
`e1000_flash_cycle_init_ich8lan`, `e1000_flash_cycle_ich8lan`, both).
`HSFSTS` (+0x04) and `HSFCTL` (+0x06) are 16-bit registers on pch2:

| Register | Bits |
| --- | --- |
| `HSFSTS` | 0 `FDONE` (cycle done), 1 `FCERR` (cycle error), 2 `DAEL` (access error log), 5 `SCIP` (cycle in progress), 14 `FDV` (flash descriptor valid), 15 `FLOCKDN` |
| `HSFCTL` | 0 `FGO`, 2:1 cycle (0 read, 2 write, 3 erase), 9:8 byte count − 1 |
| `FADDR` (+0x08) | linear flash address, 24 bits |
| `FDATA0` (+0x10) | data, least significant byte first |

1. Wait 1 µs. Cycle init: read `HSFSTS`. If `FDV` is 0 fail
   ("descriptor invalid"). Write back with `FCERR` and `DAEL` set (write 1
   to clear). If `SCIP` is 0 write `FDONE` = 1 (write 1 to clear) and go
   on, otherwise poll `SCIP` every 1 µs up to 10,000,000 times (10 s,
   "when the ME might be accessing the part") and then clear `FDONE`.
2. `HSFCTL`: byte count = size − 1 (1 or 2 bytes), cycle = read.
3. `FADDR` = region base + byte offset.
4. `HSFCTL.FGO` = 1, then poll `HSFSTS.FDONE` every 1 µs up to
   10,000,000 times. Success if `FDONE` and not `FCERR`.
5. On success take the data from `FDATA0`. On `FCERR` repeat the whole
   cycle, up to 10 more times. On a timeout without `FDONE` fail.

*Implemented in* `core/hw/pch2_nvm.c` `cycle_init`, `cycle`, `read_flash`,
with 16-bit accesses to `HSFSTS` and `HSFCTL` (`os_flash_rd16`/`wr16`),
read cycles only.

On a Q77 board `HSFSTS` reads c008 before the first cycle (`FLOCKDN`,
`FDV`, block erase size 4 KiB in bits 4:3). Every read cycle of the start
succeeds without a timeout or `FCERR` line. The `SCIP` poll, the `FCERR`
retry and bank 1 have run only against the host model.

### 6.4 Reading words

`e1000_read_nvm_ich8lan` (both): check the range against 2048 words,
detect the bank (6.2, bank 0 on error), and for each word use the shadow
RAM if it was modified (never, for us), otherwise one 2-byte flash cycle at byte
offset `(bank × bank_size + word) × 2`.

*Implemented in* `core/hw/pch2_nvm.c` `pch2_nvm_read` (no shadow RAM:
nothing is ever written).

### 6.5 The MAC address and RAR0

Neither reference reads the MAC address from the flash: after
`reset_hw` the hardware has loaded words 0-2 into `RAL0`/`RAH0`, and
`e1000_read_mac_addr_generic` (both, FreeBSD `e1000_mac.c`) takes the six bytes from `RAL0` (bytes 0-3, least significant
first) and `RAH0` (bytes 4-5). Linux fails probe if the result is not a valid
unicast address. Words 0-2 of the valid bank hold the same address (byte
0 in the low byte of word 0) and are the fallback.

*Implemented in* `core/hw/pch2.c` `read_mac_addr_pch2`.

On a Q77 board `RAL0`/`RAH0` hold the board's address with `AV` set after
the reset (no fallback to the flash).

### 6.6 Checksum

`e1000_validate_nvm_checksum_ich8lan` (both): for pch2 read word 0x19
(`NVM_FUTURE_INIT_WORD1`). If its bit 6 ("checksum valid") is clear, the
references **write** it set and rewrite the checksum (an NVM erase and
write). Then the generic check: words 0x00-0x3F sum to 0xBABA. Linux
retries the whole check three times ("ASPM may make the
first attempt fail"). **Recommendation:** read-only. Never write the
platform flash (it is shared with the BIOS and the ME), log a bad
checksum and go on with `RAL0`/`RAH0`.

*Implemented in* `core/hw/pch2_nvm.c` `pch2_nvm_check`, as the
recommendation says (one try, logged only).

On a Q77 board word 0x19 has bit 6 set and the words sum to 0xBABA at
every start. The driver does not log which of the two banks is the valid
one.

## 7. MAC reset

`e1000_reset_hw_ich8lan` (both), pch2 path:

1. Master disable (FreeBSD `e1000_disable_pcie_master_generic`,
   `e1000_mac.c`, and its counterpart in Linux): set
   `CTRL.GIO_MASTER_DISABLE` (bit 2), then poll
   `STATUS.GIO_MASTER_ENABLE` (bit 19) every 100 µs until clear, up to
   800 times (80 ms). A timeout is logged, not fatal.
2. `IMC` = 0xFFFFFFFF.
3. `RCTL` = 0 and `TCTL` = `PSP` (bit 3) only, then flush and wait 10 ms.
4. Read `CTRL`. If `check_reset_block` reports no block: add
   `CTRL.PHY_RST` (bit 31) to the reset, and on a non-managed 82579 gate
   the PHY configuration (5.3). (If blocked, only the MAC is reset. Note
   the 300 ms the check costs then, 3.3.)
5. Take the SW flag (a failure is not acted on).
6. **FreeBSD only:** read PCI configuration word 0 (vendor ID) and write
   it to `STRAP` (0x0C, read-only) "so the configuration read completes
   before the reset" (a delay against a hang if the flag polling of step
   5 overlaps the reset).
7. Write `CTRL` | `RST` (bit 26). Do not flush ("hangs the hardware").
   Wait 20 ms.
8. **FreeBSD only:** the configuration read and `STRAP` write again,
   before any MAC register access.
9. pch2: `FEXTNVM3` PHY configuration counter = 50 ms (as 5.2 step 1).
10. The reset cleared `SWFLAG`, and Linux drops its
    software lock here.
11. If `PHY_RST` was part of the reset: `get_cfg_done` (5.5, up to about
    160 ms) and `e1000_post_phy_reset_ich8lan` (5.7). Errors return.
12. `IMC` = 0xFFFFFFFF, then read `ICR` (clears it).
13. `KABGTXD` (0x3004) |= 0x00050000 (`BGSQLBIAS`).

**Linux and FreeBSD differ:** steps 6 and 8 are FreeBSD only, and Linux
also clears `CTRL_EXT.DPG_EN` for pch_ptp and later
(not pch2).

The packet buffer split is not set here for pch2 (ICH8 only). The caller
writes `PBA` before calling (section 8.1).

*Implemented in* `core/hw/pch2.c` `reset_pch2`, without FreeBSD's steps 6
and 8 (core/design.md section 10).

## 8. Hardware init, link setup and flow control

### 8.1 The driver's reset wrapper

FreeBSD `if_em.c` `em_reset` and Linux's `netdev.c`
`e1000e_reset`:

1. `PBA` (0x1000) = 26 (26 KiB receive, the rest transmit). Jumbo frames
   change it (Linux 14, FreeBSD 12), but we use none.
2. Flow control for pch2 (both): high water 0x5C20, low water 0x5048,
   pause time 0xFFFF, refresh time 0xFFFF, XON on. The requested mode is
   "full" unless configured (`e1000_setup_link_ich8lan` turns "default"
   into "full" for pch2, while pchlan gets "receive pause only").
3. `reset_hw` (section 7).
4. Linux sets DRV_LOAD at "open" for AMT parts like pch2
   (`e1000e_get_hw_control`: `CTRL_EXT` bit 28), and FreeBSD sets it in
   `em_reset` (`em_get_hw_control`). `WUC` (0x5800) = 0 (FreeBSD also
   `WUFC` = 0 when wake-up is off).
5. `init_hw` (8.2).
6. `VET` = 0x8100.
7. Linux: write the EEE advertisement (section 10,
   item 6) and, if the interface is down, power the PHY down. Then
   `get_phy_info`.

*Implemented in* `core/hw/pch2.c` (`PBA` in `reset_pch2`, `DRV_LOAD`,
`WUC`, `WUFC` and `VET` in `init_hw_pch2`, the EEE advertisement in
`setup_copper`) with flow control off (core/design.md section 10).

### 8.2 `e1000_init_hw_ich8lan`

Both:

1. `e1000_initialize_hw_bits_ich8lan`:
   - `CTRL_EXT` |= bit 22 and `PHYPDEN` (bit 20, PHY low power when the
     MAC is in D3 without wake).
   - `TXDCTL0` and `TXDCTL1` |= bit 22.
   - `TARC0` |= bits 23, 24, 26, 27.
   - `TARC1` |= bits 24, 26, 30, and bit 28 is set if `TCTL.MULR` is
     clear and cleared if it is set.
   - `RFCTL` |= `NFSW_DIS` (bit 6) and `NFSR_DIS` (bit 7) (an NFS-filter
     data-corruption erratum).
2. Identification LED init (`e1000_id_led_init_pchlan`, reads NVM word
   for the LED defaults, failures ignored).
3. Receive addresses (`e1000_init_rx_addrs_generic`): `RAR0` = the
   current address, and the others (on pch2 `SHRA[0-3]`, SW flag per
   write) are cleared.
4. `MTA[0-31]` = 0.
5. `setup_link` (8.3).
6. `TXDCTL0` and `TXDCTL1`: `WTHRESH` = 1 with `GRAN` (descriptor
   granularity), `PTHRESH` = 31 (`E1000_TXDCTL_FULL_TX_DESC_WB`,
   `E1000_TXDCTL_MAX_TX_DESC_PREFETCH`).
7. No-snoop off: snoop everything (`e1000_set_pcie_no_snoop_generic` with
   the complement of "no snoop all", which writes `GCR`).
8. `CTRL_EXT` |= `RO_DIS` (bit 17, relaxed ordering off).
9. Clear the statistics (read every counter, and
   `e1000_clear_hw_cntrs_ich8lan` also clears the PHY's half-duplex
   counters on page 778).

**Linux and FreeBSD differ:** Linux runs its K1 parameter
reconfiguration first (only effective on pch_mtp and later).

*Implemented in* `core/hw/pch2.c` `init_hw_pch2`, `hw_bits_pch2`,
`clear_shra`, without the identification LED and the PHY's page-778
counters.

### 8.3 `e1000_setup_link_ich8lan`

1. Requested flow control "default" becomes "full" on pch2.
2. If the PHY reset is not blocked: `setup_physical_interface` =
   `e1000_setup_copper_link_ich8lan` (8.4). **Linux and FreeBSD differ:**
   Linux returns success right away when blocked and
   skips all of 8.3, while FreeBSD skips only the PHY part and still
   programs flow control.
3. `FCTTV` (0x170) = pause time. For the 82579 also `FCRTV_PCH` (0x5F40)
   = refresh time and 769.27 = pause time.
4. `e1000_set_fc_watermarks_generic`: if transmit pause is part of the
   mode, `FCRTL` (0x2160) = low water | `XONE` (bit 31) and `FCRTH`
   (0x2168) = high water. Otherwise both are 0.

The ICH/PCH code never writes `FCAL`/`FCAH`/`FCT`: on the PCH offset 0x28
is `FEXTNVM`, not `FCAL`.

*Implemented in* `core/hw/pch2.c` `setup_link_pch2` (the FreeBSD branch
when blocked).

### 8.4 Copper link setup for the 82579

`e1000_setup_copper_link_ich8lan` (both, and `e1000_setup_copper_link_pch_lpt`
is for pch_lpt and later only):

1. `CTRL`: set `SLU` (bit 6), clear `FRCSPD` and `FRCDPX`.
2. Kumeran 0x4 (timeouts) = 0xFFFF, and Kumeran 0x9 (in-band
   parameters) |= 0x3F ("erroneous timeouts at 10 Mb/s").
3. PHY type 82579: `e1000_copper_link_setup_82577` (`e1000_phy.c`).
   0.22 (`I82577_CFG_REG`) |= bit 15 (assert CRS on transmit, needed for
   half duplex) | bits 11:10 (downshift). 0.18 (`I82577_PHY_CTRL_2`) MDI
   mode bits 10:9 = automatic MDI/MDI-X (bit 10). Master/slave from
   0.9 is left to the hardware default (`e1000_set_master_slave_mode`).
4. `e1000_setup_copper_link_generic`: autonegotiation (advertise
   10/100/1000 as configured in 0.4 and 0.9, flow control bits from the
   requested mode, `e1000_phy_setup_autoneg`), then BMCR |= autoneg
   enable | restart (`e1000_copper_link_autoneg`), with no waiting for
   completion (both drivers set `autoneg_wait_to_complete` = 0). Then a
   short link check (10 polls, `COPPER_LINK_UP_LIMIT`). If the link is
   up, set the collision distance and resolve flow control.

Forced speed and duplex go through `e1000_phy_force_speed_duplex_82577`
instead of step 4 (both, with `e1000_phy_force_speed_duplex_setup`):

- Flow control off.
- `CTRL` |= `FRCSPD` | `FRCDPX`, `SPD_SEL` and `ASDE` cleared, `FD` and
  `SPD_100` as forced (`SLU` stays from step 1). The collision distance
  is set and `CTRL` written.
- Then 0.0 is read, `AN_ENABLE` cleared, `FULL_DUPLEX` and `SPEED_100`
  set as forced, `SPEED_1000` cleared, and it is written without a reset
  or restart (the 82577 family's `commit` is a software reset, but
  neither reference calls it on this path, and Linux's
  82579 loopback test also forces 0.0 without one).
- 1 µs, and no wait for the link (`autoneg_wait_to_complete` 0).

The link-up check then returns "forced" (`-E1000_ERR_CONFIG`) after
the workarounds of section 11, without flow-control resolution. Steps 1-3
and the Kumeran writes are the same as with autonegotiation. Against a
partner that autonegotiates, the partner's parallel detection gives it
the forced speed at half duplex: a forced full duplex is a duplex
mismatch (late collisions, reduced but nonzero traffic).

MDI/MDI-X with a forced speed: both references keep 0.18 at automatic
MDI/MDI-X on this path (`phy.mdix` 0, and Linux's ethtool
interface refuses a manual MDI setting with a forced speed because not every part
allows one then), while their IGP and M88
forced paths clear auto-crossover and force MDI ("requires MDI forced
whenever speed and duplex are forced"). 0.18 bits 10:9: 1x automatic,
00 manual MDI, 01 manual MDI-X (`I82577_PHY_CTRL2_*`). 0.26 bit 11 shows
the MDI-X state the PHY runs.

On a Q77 board against an autonegotiating gigabit switch port, a forced
100 half and 100 full gave no link on either side for 5 minutes, with
automatic MDI/MDI-X (`CTRL` 00101940, 0.0 2000 or 2100 as written, 0.1
7949: no link, 0.26 0100 then 0300, 770.17 d004: K1 on) and with manual
MDI (0.18 800a, 0.26 0100, 770.17 9004: K1 off, `STATUS` 40080080). With
the driver autonegotiating against the same port the 82579 resolves
MDI-X (0.26 1ac7, 0940) or MDI (12c7), so the port does automatic
MDI/MDI-X. Manual MDI-X with a forced speed is untried (`ROADMAP.md`).
Against the same port fixed at 100 the 82579 resolved MDI-X itself (0.26
0940, section 11), the one hint that such a port wants it. The registry's
`DebugMdix` (2 = MDI-X) sets it without a rebuild (ndis/design.md
section 8).

A restricted advertisement is the same step 4 with fewer bits:
`e1000_phy_setup_autoneg` clears 0.4's 10/100 bits and 0.9's 1000 bits
(9:8) and sets those of `phy.autoneg_advertised` (`ADVERTISE_10_HALF`
0x01, `_10_FULL` 0x02, `_100_HALF` 0x04, `_100_FULL` 0x08, `_1000_FULL`
0x20, while `_1000_HALF` is refused, "request denied"). Linux's
ethtool interface sets that mask with `autoneg on advertise
...`. Autonegotiation then resolves
the one common mode, or no link if the partner offers none of them.

On a Q77 board against an autonegotiating gigabit switch port:
`SpeedDuplex` 5 (0.4 0001, 0.9 0200) links at 1000 full after 2.9 s, 4
(0.4 0101) at 100 full after 1.7 s, 2 (0.4 0041) at 10 full after 1.7 s,
and the switch shows the same mode each time. 1 (0.4 0021, 10 half) gets
no link for 5 minutes, with 0.1 7949 and the partner's 0.5 0000
throughout, and 3 (100 half) no link either: a gigabit switch port
offers no half duplex. A partner that offers half duplex is untried
(`ROADMAP.md`).

*Implemented in* `core/hw/pch2.c` `setup_copper`, `copper_setup_82577`,
`autoneg`, `force_speed_duplex`. The `SpeedDuplex` values 0-5 of
`install/W98E1KE.INF` map one to one onto `enum e1k_speed_duplex`. Each
is advertised alone with autonegotiation on, and 1-4 are forced only
with the registry's `ForceLink` (core/design.md section 10 "Link
modes"). The implementation differs in three points. It has no short
link check. With a forced speed it sets 0.18 to manual MDI and K1 by the
forced speed before forcing (core/design.md section 10), unless
`DebugMdix` sets MDI or MDI-X (in both modes, `hw->mdix`, the
references' `phy.mdix` 1 and 2). And it does the link-up work by the
link's speed (section 10 item 4).

## 9. Receive and transmit unit settings

What the drivers' configure paths write on pch2 (Linux's
`netdev.c` `e1000_configure_tx`, `e1000_setup_rctl`,
`e1000_configure_rx`, and FreeBSD `if_em.c`
`em_initialize_transmit_unit`, `em_initialize_receive_unit`):

| Item | Linux | FreeBSD |
| --- | --- | --- |
| Receive descriptors | extended (`RFCTL.EXTEN`, bit 15) | extended (`RFCTL.EXTEN`) |
| Transmit descriptors | legacy | legacy |
| `RCTL` | `EN`, `BAM`, `RDMTS` half, multicast offset, `SECRC` (CRC stripped), 2 KiB buffers, no `LPE`, no `SBP` | same |
| Jumbo workaround off | `e1000_lv_jumbo_workaround_ich8lan(false)` before `RCTL` is read | same, but after `RCTL` is read and before it is written |
| `RXDCTL` | left at reset value (pch2 has no `FLAG2_DMA_BURST`) | left (jumbo only: `| 3`) |
| `TXDCTL` | from `init_hw` (8.2 step 6) | rewritten: `PTHRESH` 31, `HTHRESH` 1, `WTHRESH` 1, bit 22, `GRAN`, `LWTHRESH` 1 |
| `TIPG` | not written, `IPGT` set at link-up (section 11) | `IPGT` 8, `IPGR1` 8, `IPGR2` 6 |
| `ITR` | 20,000 interrupts/s at start (dynamic mode "3") | 8,000/s (`EM_INTS_DEFAULT`) |
| `RDTR` / `RADV` | 0 / 8 (units of 1.024 µs, and `RADV` acts only with `RDTR` set) | 0 / 64 |
| `TIDV` / `TADV` | 8 / 32 | 64 / 64 |
| `CTRL_EXT.IAME`, `IAM` | set, `IAM` = 0xFFFFFFFF | not set |
| `TARC` speed-mode and queue erratum bits | 82571 family only | 82571 family only |

**Order that matters:** `e1000_lv_jumbo_workaround_ich8lan(false)` writes
`RCTL` with `SECRC` cleared (its "hardware default"). The driver's final
`RCTL` write must come after it, or CRC stripping is lost.

**Recommendation:** extended receive descriptors on pch2 (what both
references run, while legacy works on the family but is not what they
exercise), the same for the 82574L so `core/` has one receive format,
and `RDTR` = 0 as design section 6 says.

*Implemented in* `core/rxtx.c`, `core/filter.c` (shared with the 82574L,
core/design.md sections 4 and 6) and `core/hw/pch2.c` `init_hw_pch2`,
which runs the jumbo workaround before `e1k_set_filter`'s `RCTL` write.

## 10. The 82579 workarounds

Each item: what it does, the source, when it runs, whether it applies to
pch2, and its cost or risk. "Both" means Linux and FreeBSD.

1. **MDIO slow mode** (`e1000_lv_phy_workarounds_ich8lan`, both): 769.16
   bit 10 after every PHY reset, before any other PHY access. Applies.
   Cost: slower MDIO. Risk if skipped: PHY reads fail or return garbage.
2. **MSE threshold and link drop** (same function, (flag)): EMI 0x084F =
   0x0034 (mean-square-error threshold raised so the link survives
   noise) and EMI 0x2411 = 0x0005 (drop the link after the threshold is
   hit 5 times). After every PHY reset. Applies. Cheap.
3. **LPI update timer** (`e1000_post_phy_reset_ich8lan`, both): EMI
   0x4805 = 0x1387 (200 µs) after every PHY reset. Applies. Cheap.
4. **K1 at link-up** (`e1000_k1_workaround_lv`, both, from
   `check_for_copper_link`). It acts only if 0.26 shows link up and
   autonegotiation complete (never true on a forced link or a link by
   parallel detection, so both references leave K1 on there at
   100 Mb/s). At 1000 or 100 Mb/s it clears K1 enable (770.17 bit 14)
   ("packet drop at 1G/100"), and at 10 Mb/s it sets `FEXTNVM4` (0x24)
   bits 2:0 (beacon duration) to 16 µs. Applies, on every link-up. K1 is re-enabled only by
   the next PHY reset. `e1000_configure_k1_ich8lan` (Kumeran 0x7 bit 1
   plus a forced-speed pulse on `CTRL`/`CTRL_EXT.SPD_BYPS`) is **not**
   called on pch2 (pchlan, and pch_mtp and later with `FLAG2_DISABLE_K1`).
5. **TIPG and receive latency at 10 Mb/s half duplex**
   (`e1000_check_for_copper_link_ich8lan`, both): at link-up, `TIPG.IPGT`
   (bits 9:0) = 0xFF and EMI 0x3412 (`I82579_RX_CONFIG`) = 0 at
   10/half. Otherwise `IPGT` = 0x08 and EMI 0x3412 = 1. Applies. Cheap.
6. **EEE** (`e1000_set_eee_pchlan`, both), (flag). Read 772.20
   (`I82579_LPI_CTRL`) and clear bits 14:13. Unless EEE is disabled, read
   the partner's ability (EMI 0x040F) and our advertisement (EMI 0x040E)
   and set bit 14 for 1000 and bit 13 for 100 (100 only if the partner
   also advertises 100 full duplex in 0.5) where both sides support it.
   For the 82579 clear bit 2 of EMI 0x4412 (100 Mb/s PLL shut-down in
   LPI). Read EMI 0x182E (clears the "LPI received" bits), then write
   772.20.
   On the 82579 LPI must not start earlier than 1 s after link-up (some
   switches lose the link). **Linux and FreeBSD differ:** Linux
   has EEE on by default for the 82579: its `e1000e_reset`
   writes the advertisement (100TX and 1000T, or 0 when disabled) to EMI
   0x040E, and the PHY task 2 s after link-up calls
   `e1000_set_eee_pchlan`, while `check_for_copper_link` calls it only
   for PHYs newer than the 82579. FreeBSD defaults EEE off
   (`hw.em.eee_setting` = 1 means disabled) and never calls the function
   for the 82579 outside suspend, so it leaves the PHY's own defaults.
   **Recommendation:** EEE off by default (it adds wake latency, design
   section 6): advertisement 0 and both `LPI_CTRL` enables cleared. An
   Advanced property could turn it on, with the 1 s delay.
7. **Jumbo workaround off** (`e1000_lv_jumbo_workaround_ich8lan(false)`,
   both, from the receive setup): sets 769.20 bit 14 (receive path off),
   then restores hardware defaults: `FFLT_DBG` (0x5F04) bits 17:14 = 0,
   `RCTL.SECRC` = 0, Kumeran 0x1 bit 0 = 0, Kumeran 0x10 bits 11:8 = 0xB,
   769.23 bits 11:5 = 0, 769.16 bit 13 = 1, 776.20 bits 11:2 = 8, 776.23
   = 0x7E00, 770.17 bit 10 = 0. Finally it clears 769.20 bit 14. Applies
   (run with "false" at every receive setup). About 20 PHY accesses,
   see section 9 for the `RCTL` order.
8. **Receive addresses in the PHY** (`e1000_copy_rx_addrs_to_phy_ich8lan`,
   both): copies `RAL`/`RAH` of all 5 entries into page 800. Only called
   by the jumbo workaround with "true" and by the wake-up set-up. Not
   needed for standard frames without wake-up.
9. **Half-duplex preamble** (`check_for_copper_link`, both): at link-up
   770.16 bits 14:12 = 1 if `STATUS.FD` is clear, else 0. Applies.
10. **MAC register write arbiter** (Linux's
    `netdev.c` `__ew32_prepare`, `e1000e_update_rdt_wa`,
    `e1000e_update_tdt_wa`, flag `FLAG2_PCIM2PCI_ARBITER_WA`): on an
    82579 **with the ME active** (`FW_VALID`), before every MAC register
    write poll `FWSM.PCIM2PCI` (bit 24) every 50 µs, up to 2000 times.
    After writing `RDT`/`TDT` read it back and, if it differs, disable receive and reset the
    adapter, logging that the ME firmware caused an invalid tail. Applies to pch2 only, and
    only with the ME active. **FreeBSD does not have it.** Cost: one
    extra register read per write. The driver does it whenever the probe
    finds `FW_VALID` set (core/design.md section 10, "Register writes"):
    an ME "disabled" in the BIOS may still run.
11. **PHY statistics** (Linux's `netdev.c`
    `e1000e_update_phy_stats`,
    `FLAG2_HAS_PHY_STATS`): in half duplex, collision, defer and
    "no CRS" counters are read from PHY page 778 (each an upper and a
    lower register) instead of the MAC's `SCC`, `ECOL`, `MCC`, `LATECOL`,
    `COLC`, `DC`, `TNCRS`. Applies to pch2. Costs PHY accesses per
    statistics update in half duplex only.
12. **Not pch2:** ULP (pch_lpt+), SMBus forcing and `CTRL_EXT.LPCD`
    (pch_lpt+), K1 gig workaround and link stall fix (pchlan), the
    82578/82577 IPG and jumbo fixes, `CRC_OFFSET` (pchlan), I217/I218
    PLL clock gate, LTR/OBFF, `FEXTNVM6` K1-off, ECC (pch_lpt+),
    `FLAG2_DMA_BURST` and its `TIDV`/`RDTR` flush on hang (82571 family,
    80003es2lan), Linux's "receive descriptor ring flush"
    before reset
    (pch_spt+), `e1000e_flush_lpic` (only logs `LPIC` at shutdown).

*Implemented in* `core/hw/pch2_phy.c`. Items 1-3 are in
`pch2_post_phy_reset`. Items 4, 5 and 9 are in
`pch2_link_up_work_locked` (item 4 by the link's speed in `STATUS`
whenever the link is up, `pch2_k1_for_speed_locked`: neither reference
disables K1 on a forced link or one by parallel detection, because 0.26
never shows autonegotiation complete there, core/design.md section 10).
Item 6 is done as "off" in `pch2_eee_off_locked` (at set-up and at each
link-up), item 7 in `pch2_jumbo_workaround_off`, and item 10 in the
register write path whenever the probe finds `FW_VALID` set
(core/design.md section 10, "Register writes"). Not implemented: 8 and
11 (core/design.md section 10).

## 11. Link change

On `ICR.LSC` (FreeBSD also on `RXSEQ`) both drivers mark "link status unknown" and run
`e1000_check_for_copper_link_ich8lan` (Linux from its
watchdog task, FreeBSD from the admin task). pch2 steps:

1. If the status is known, return. (Linux clears the mark
   here and sets it again on every early exit, while FreeBSD clears it
   only after a link-up.)
2. Read link from BMSR (`e1000_phy_has_link_generic`, one try, with BMSR
   read twice because the link bit latches low).
3. If link: read speed and duplex from `STATUS` (bit 0 `FD`, bits 7:6
   speed: 0 = 10, 1 = 100, 2 or 3 = 1000,
   `e1000_get_speed_and_duplex_copper_generic`), then section 10 item 5
   (`TIPG`, EMI 0x3412, (flag) around the EMI write).
4. Clear the stored partner EEE ability.
5. If no link: done (status stays unknown).
6. Link: section 10 item 4 (K1), item 9 (preamble).
7. Downshift check (`e1000_check_downshift_generic`: a link at a lower
   speed than advertised is logged).
8. EEE: not here for the 82579 (section 10 item 6).
9. Collision distance (`TCTL.COLD`) and flow control resolution from the
   autonegotiation result (`e1000_config_fc_after_link_up_generic`:
   `CTRL.TFCE`/`RFCE`, `FCTTV`).

Linux then (watchdog, `netdev.c` `e1000_watchdog_task`) reads
`get_link_up_info`, sets the transmit hang timeout factor (×10 at 100,
×16 at 10 Mb/s), enables `TCTL.EN`, reports carrier, and arms the 2 s PHY
task that enables EEE on the 82579. On link loss with transmit
descriptors pending it resets the adapter, because the controller stops DMA then.

**Cost for the NDIS side:** a link-up runs about ten PHY accesses, each
1.1 s in the worst case. The driver does this in
`MiniportHandleInterrupt` (docs/design.md "Latency and interrupts"). The
waits there must be busy-waits, so the worst case matters. Its duration
is unmeasured (`ROADMAP.md`).

*Implemented in* `core/link.c` `e1k_link_update` (state from `STATUS`) and
`core/hw/pch2.c` `link_change_pch2` with a bounded flag wait and a retry
(ndis/design.md section 4).

On a Q77 board against a gigabit switch the link comes up at 1000 Mbit/s
full duplex 2.4 to 3.0 s after the PHY reset of the driver's start
(`STATUS` 40080083), and at 100 or 10 full after 1.7 s (section 8.4). A
3 s link wait at start is therefore too short: the driver would indicate
"disconnected" and then "connected". 5 s covers it. The link-up work
runs at once (`HV_M_STATUS` 1ac7 or 12c7, `TIPG` 00602008), never
deferred. Over 20 link drops (the switch port down for 5 s and up again)
every link-up came at 1000 full with the link-up work at once, and the
board answered a ping 3.0 to 4.1 s after the port came up. A MAC reset
with `PHY_RST` on a running link rewrites the 50 extended-configuration
entries and drops the link once: about 2.5 s pass without traffic, and
6.8 s when sends are pending behind the 2 s hang check. Over ten hours of
traffic the link stayed up without a change, `RXO` stayed 0 and no bad
receive descriptor appeared.

With the switch's port fixed at 100 full the link comes up by parallel
detection at 100 half (`STATUS` 40080042, `HV_M_STATUS` 0940: link,
100, MDI-X, no autonegotiation complete). With K1 left on, as the
references do there, no traffic passes at all. With K1 off the PHY shows
the same 0.26 0940 (100, half duplex by parallel detection, IEEE 802.3
clause 28) while the MAC's `STATUS` says 10 half (40080002), and no ping
is answered.
The MAC's speed comes from the PHY over Kumeran (`CTRL` 00100240:
`SLU`, neither `FRCSPD` nor `ASDE`), and neither reference checks it
against the PHY: after autonegotiation "Auto Speed Detection takes care
of MAC speed/duplex configuration" (`e1000_check_for_copper_link_ich8lan`
then only sets the collision distance), and the MAC is forced only on
the forced path (`e1000_phy_force_speed_duplex_setup`). A MAC at 10
behind a PHY at 100 passes nothing. Whether the partner ran at 10 or 100
then is not known.
**Recommendation** (our own): on a link by parallel detection (0.26 link
without autonegotiation complete) whose `STATUS` speed differs from
0.26's or shows full duplex, force the MAC to 0.26's speed at half
duplex as the forced path writes `CTRL`, do the link-up work by that
speed, and free the MAC's speed again at link down.

*Implemented in* `core/hw/pch2_phy.c` `mac_to_phy_speed` (from
`pch2_link_up_work_locked`) and `core/hw/pch2.c` `link_change_pch2` (the
release at link down, and a reset clears it too), with a `W` line naming
both speeds.

## 12. Shutdown, halt and a warm reboot

**What Linux does at shutdown without wake-up**
(`netdev.c` `e1000_shutdown` → `__e1000_shutdown`, after `e1000e_down`).
`e1000e_down` clears `RCTL.EN` and `TCTL.EN`, flushes, waits 10 ms,
masks interrupts (`IMC`) and runs `e1000e_reset`. Then `WUC` = 0, `WUFC` = 0, power
the PHY down (`e1000_power_down_phy_copper_ich8lan`: BMCR power-down bit
11 and 1 ms, **skipped** when manageability is on or the PHY reset is
blocked), clear DRV_LOAD (`e1000e_release_hw_control`), disable bus
mastering in PCI configuration space.

**With wake-up armed** only: `e1000_suspend_workarounds_ich8lan` (both):
`PHY_CTRL.GBE_DISABLE` set (gigabit off in Sx), OEM bits for D3 (LPLU
and gigabit-disable copied into 768.25, restart autonegotiation), the
SMBus address rewritten to the PHY, then the wake-up filters. The next
driver's `e1000_resume_workarounds_pchlan` (pch2 and later) reruns 5.1.

**FreeBSD** (`if_em.c` `em_if_shutdown` → `em_if_suspend`): releases
manageability and DRV_LOAD and arms wake-up as configured. It calls
`e1000_suspend_workarounds_ich8lan` for pch parts when wake-up is set.

**Recommendation for the Windows 98 driver** (no power management, no
wake-up, for `MiniportHalt` and the shutdown handler):

1. Mask interrupts (`IMC` = 0xFFFFFFFF), clear `RCTL.EN` and `TCTL.EN`,
   flush, wait 10 ms so no DMA is in flight. The shutdown handler must not
   touch memory that Windows may already have released.
2. Master disable and a MAC reset (section 7, with the PHY reset when not
   blocked). This leaves the MAC as after power-on reset with `RAL0`/`RAH0`
   reloaded, so the BIOS, a boot ROM or the next driver after a warm
   reboot find a known state. A warm reboot of this PCH also asserts the
   platform reset, so this is belt and braces.
3. Clear DRV_LOAD, `WUC` = 0, `WUFC` = 0.
4. Leave the PHY powered and `PHY_CTRL`/OEM bits alone (no LPLU, no
   gigabit disable): a powered-down PHY would need the next driver to
   power it up, which DOS packet drivers and boot ROMs do not all do.
5. Do not run the suspend workarounds (they exist for wake-up in Sx).

A warm reboot needs nothing more: after warm restarts and cold boots the
driver's next start finds the PHY answering at once and the link at 1000
full in 2.4 to 3.0 s (section 5.4).

*Implemented in* `core/hw.c` `e1k_hw_stop` with `core/hw/pch2.c`
`reset_pch2` and `release_pch2`, as the recommendation says.

**A disable and enable without a reboot** (Device Manager, or
`DEVCYCL.EXE`: Windows 98 SE's NDIS calls the shutdown handler, then
`MiniportHalt`, and at the enable a new `MiniportInitialize`). What the
references do when a driver takes the controller again without a
platform reset is their resume (Linux's `netdev.c`
`__e1000_resume`). The operating system's PCI core first puts the
function into D0 and restores its configuration header (FreeBSD
`pci_cfg_restore`, and `pci_set_power_state` with `pci_restore_state`
for Linux). Then come `e1000_resume_workarounds_pchlan`
(the power-on flow of 5.1 again), `e1000_power_up_phy` (0.0 power-down
bit cleared), `WUS` cleared, `e1000e_reset` and `DRV_LOAD`. The probe path is the same
after `pci_enable_device`, which also sets D0. Neither driver checks the
power state itself. On a Q77 board Windows 98 SE gave the function new
resources at the enable (BAR0 at f0000000, with PCI command 0007 and
`PMCSR` 2000: D0), and the registers of
BAR0's first 4 KiB read values no 82579 has (`CTRL` e600ba00 to
e800ba01, `STATUS` 00030083 to 006b0483 with bits 16-23 changing,
`EXTCNF_CTRL`, `FEXTNVM`, `PHY_CTRL` 0). The software flag seemed never
to stick, while `MDIC`, the rings and BAR1 worked. These were not the
82579's registers: a device hidden from configuration space decodes
f0000000-f0000fff on that board and reads those values with the 82579
elsewhere (docs/windows98-ndis.md "Resources"), and Windows 98 does not
know it is there. A reboot cures it, and the same cycle on QEMU's
82574L works. **Recommendation**: nothing of the controller's state
needs repairing after a disable and enable. Check that no other device
answers in the BARs before using them (core/design.md section 2), and
still put the function into D0 with the header restored when it is not
there (what the references' PCI cores guarantee). The function reset by
D3hot to D0 (PCI PM, `No_Soft_Reset` clear, which reloads the MAC from
the NVM as a power-on does) for a flag that does not hold with the ME
off is kept as a guard. It cannot help
against a second decoder. The Advanced Features FLR the 82579 advertises
is not used: Linux marks it as one that hangs the device (its PCI
quirk `quirk_no_flr`, outside the fetched `ref/linux` subtree, for
0x1502 and 0x1503).

*Implemented in* `core/pci.c` (`e1k_pci_power_up` from
`ndis/init.c` before BAR0 is mapped, `e1k_pci_bar_check` after each BAR
is mapped, `e1k_pci_pm_reset`) and
`core/hw/pch2.c` `probe_recover` and `power_up_phy`, as core/design.md
section 10 ("Re-enable") describes.

## 13. Interrupts and INTx sharing

- `ICR` (0xC0) is read-to-clear: one read returns and clears all causes,
  masked ones included. Bit 31 `INT_ASSERTED` says the controller is
  asserting its interrupt (an unmasked cause is pending). Both ISRs
  (FreeBSD `if_em.c` `em_intr`, Linux's `netdev.c`
  `e1000_intr`) return "not mine" when `ICR` is 0 or `INT_ASSERTED` is
  clear. Writing `ICR` with 1s also clears, and `ICS` (0xC8) sets causes
  (both drivers fire `LSC` through `ICS` at start to run the first link
  check, and Linux also fires `RXDMT0` every 2 s to make
  sure the receive ring is cleaned).
- `IMS` (0xD0) sets mask bits (enables), `IMC` (0xD8) clears them. Both
  enable `RXT0`, `TXDW`, `RXDMT0`, `RXSEQ`, `LSC` (`IMS_ENABLE_MASK`).
- `IAM` (0xE0) and `CTRL_EXT.IAME` (bit 27): with `IAME` set, a read of
  `ICR` that finds `INT_ASSERTED` also clears the `IAM` bits from `IMS`
  (auto-mask). Linux sets both (`IAM` = all ones) on
  every family and relies on it, while FreeBSD leaves `IAME` clear on
  pch2 and masks with `IMC`.
- The PCH LAN function has MSI (Linux uses it when
  available) and no MSI-X. With INTx the line may be shared through the
  PCH's PIRQ routing.
- `ITR` (0xC4): minimum interval between interrupts in units of 256 ns
  (rate × 256)), and 0 = off. On a Q77 board the median round trip of a
  ping from a host on the same switch is 0.120 ms with `ITR` 0, 0.123
  with 78 (the driver's "low latency", its default), 0.166 with 195
  ("balanced") and 0.270 with 488 ("high throughput"). Throughput with
  default socket buffers falls only at 488. The tables are in
  docs/performance.md.
- **Consequence for a shared line:** while the driver has masked the
  controller (between the ISR and the end of `MiniportHandleInterrupt`),
  an ISR call caused by another device that reads `ICR` clears our
  latched causes without `INT_ASSERTED` (masked). Receive and transmit
  survive that (the rings are walked anyway), but a lost `LSC` delays the
  link change. **Recommendation:** the ISR does not read `ICR` while the
  driver itself holds the controller masked (a software flag), and
  `MiniportHandleInterrupt` reads `ICR` once more before unmasking. The
  ISR claims the interrupt when `ICR` has one of the causes it enabled,
  not on `INT_ASSERTED` alone: QEMU's model sets `INT_ASSERTED` for masked
  causes too (`docs/hw/82574.md` section 7), so one rule serves both.
- Nothing in the references' interrupt handling is specific to pch2 for
  INTx, and the ECC cause (`ICR` bit 22) is pch_lpt+.

## 14. What the 82574L does not have
The comparison of the two families, with what `core/hw/pch2.c` has and
the 82574L path (QEMU's model) does not, is `docs/hw/82574.md` section 8.
None of the pch2 side can be tested in the VM (design direction 10).

## 15. Register reference

### 15.1 MAC registers (BAR0) used on pch2 beyond `core/regs.h`

| Offset | Name | Bits used |
| --- | --- | --- |
| 0x00000 | `CTRL` | 2 `GIO_MASTER_DISABLE`, 6 `SLU`, 9:8 forced speed, 11 `FRCSPD`, 12 `FRCDPX`, 16 `LANPHYPC_OVERRIDE`, 17 `LANPHYPC_VALUE`, 26 `RST`, 27 `RFCE`, 28 `TFCE`, 31 `PHY_RST` |
| 0x00008 | `STATUS` | 0 `FD`, 1 `LU`, 7:6 speed, 9 `LAN_INIT_DONE` (write 0 to clear), 10 `PHYRA` (write 0 to clear), 19 `GIO_MASTER_ENABLE` |
| 0x0000C | `STRAP` | read-only, 23:17 SMBus address |
| 0x00018 | `CTRL_EXT` | 12 `LSECCK`, 15 `SPD_BYPS`, 17 `RO_DIS`, 20 `PHYPDEN`, 22 (set by init), 27 `IAME`, 28 `DRV_LOAD` |
| 0x00020 | `MDIC` | section 4.1 |
| 0x00024 | `FEXTNVM4` | 2:0 K1 beacon duration (3 = 16 µs, 7 = 8 µs) |
| 0x00028 | `FEXTNVM` | 27 `SW_CONFIG_ICH8M` (software LCD and OEM configuration) |
| 0x00034 | `KMRNCTRLSTA` | 15:0 data, 20:16 offset, 21 `REN` |
| 0x0003C | `FEXTNVM3` | 27:26 PHY configuration counter (10b = 50 ms) |
| 0x000E0 | `IAM` | auto-mask bits |
| 0x000FC | `LPIC` | EEE LPI timer (Linux only logs it) |
| 0x00E00 | `LEDCTL` | copied to 768.30 |
| 0x00F00 | `EXTCNF_CTRL` | 0 LCD write enable, 3 OEM write enable, 5 `SWFLAG`, 7 `GATE_PHY_CFG`, 27:16 extended configuration pointer (dwords) |
| 0x00F08 | `EXTCNF_SIZE` | 23:16 extended configuration length |
| 0x00F10 | `PHY_CTRL` | 1 `D0A_LPLU`, 2 `NOND0A_LPLU`, 3 `NOND0A_GBE_DISABLE`, 6 `GBE_DISABLE` |
| 0x01000 | `PBA` | 26 (KiB receive) |
| 0x03004 | `KABGTXD` | `BGSQLBIAS` 0x00050000 |
| 0x03840, 0x03940 | `TARC0`, `TARC1` | section 8.2 |
| 0x03928 | `TXDCTL1` | as `TXDCTL0` |
| 0x05438 + 8n, 0x0543C + 8n | `SHRAL[n]`, `SHRAH[n]` | n = 0-3 |
| 0x05800, 0x05808 | `WUC`, `WUFC` | 0 |
| 0x05B54 | `FWSM` | section 3.2 |
| 0x05F04 | `FFLT_DBG` | 17:14 (jumbo workaround) |
| 0x05F40 | `FCRTV_PCH` | flow control refresh time |
| 0x05F50 + 4n | `PCH_RAICC[n]` | jumbo workaround "on" only |

### 15.2 Flash registers (BAR1)

`GFPREG` +0x00, `HSFSTS` +0x04 (16 bit), `HSFCTL` +0x06 (16 bit), `FADDR`
+0x08, `FDATA0` +0x10. The bits are in section 6.3.

### 15.3 PHY registers

| Register | Name | Use |
| --- | --- | --- |
| 0.0-0.10 | IEEE (BMCR, BMSR, ID, ANAR, ANLPAR, 1000T control/status) | link, autonegotiation, ID 0x0154/0x009x |
| 0.16, 0.17 | EMI address, data | section 4.4 |
| 0.18 | `I82577_PHY_CTRL_2` | 10:9 MDI/MDI-X |
| 0.22 | `I82577_CFG_REG` | 15 CRS on transmit, 11:10 downshift |
| 0.26 | `HV_M_STATUS` | 6 link up, 9:8 speed (01 100, 10 1000), 12 autonegotiation complete |
| 0.31 | page select | `page << 5` |
| 768.25 | `HV_OEM_BITS` | 2 LPLU, 6 gigabit disable, 10 restart autonegotiation |
| 768.26 | `HV_SMB_ADDR` | 6:0 address, 7 valid, 9 PEC |
| 768.30 | `HV_LED_CONFIG` | from `LEDCTL` |
| 769.16 | `HV_KMRN_MODE_CTRL` | 10 MDIO slow, 13 (jumbo workaround) |
| 769.17 | `BM_PORT_GEN_CFG` / wake-up enable | 2 wake-up page access, 4 host wake-up, 5 ME wake-up |
| 769.20 | (DFT control) | 14 receive path off during the jumbo workaround |
| 769.23 | | 11:5 (jumbo workaround) |
| 769.27 | | flow control pause time |
| 770.16 | `HV_KMRN_FIFO_CTRLSTA` | 14:12 preambles removed |
| 770.17 | `HV_PM_CTRL` | 14 K1 enable, 10 (jumbo workaround) |
| 772.20 | `I82579_LPI_CTRL` | 13 EEE at 100, 14 EEE at 1000 |
| 776.20, 776.23 | | jumbo workaround |
| 778.16-30 | statistics page | half-duplex counters |
| 800.* | wake-up page | `BM_RAR_*`, `BM_MTA`, `BM_RCTL`, `BM_WUC` |

EMI registers (section 4.4): 0x040E EEE advertisement (bit 1 100TX, bit 2
1000T), 0x040F partner EEE ability, 0x0410 EEE capability, 0x084F MSE
threshold, 0x182E PCS status (read clears LPI received), 0x2411 MSE link
down count, 0x3412 receive configuration, 0x4412 LPI PLL shut (bit 2:
100 Mb/s), 0x4805 LPI update timer.

Kumeran registers (section 4.5): 0x1 control, 0x4 timeouts, 0x7 K1
configuration (bit 1 K1 enable), 0x9 in-band parameters, 0x10 half-duplex
control.
