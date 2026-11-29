# Hardware reference

The hardware facts W98E1KE relies on: the PCH LAN controller with the
Intel 82579 PHY (family `pch2lan`) that the driver is for, and the Intel
82574L that QEMU emulates. The documents here describe registers and
sequences as the reference sources implement them, each step citing its
source function, with the values read on one Intel Q77 board with the ME
disabled where they matter. Code in `core/hw/` cites them by section
number. Open work is in `ROADMAP.md`, not here. Adding another family of
the e1000e line starts at [adding-a-nic.md](../adding-a-nic.md).

## Files

| File | What it is |
| --- | --- |
| `pch2.md` | The 82579 and the PCH LAN MAC: identification, ownership (software flag, `FWSM`, the ME), PHY access and power-on, the NVM in the platform flash, reset, link setup, the 82579 workarounds, link change, shutdown, interrupts, and the register reference. The specification for `core/hw/pch2.c`. |
| `82574.md` | The 82574L: reset, EEPROM, PHY, link setup, interrupts, descriptor formats, what QEMU's `e1000e` model implements and ignores, and the two families compared. The specification for `core/hw/82574.c`. |

## Reference sources

Fetched into `ref/` (gitignored) by `tools/gen/fetch-refs.sh`: shallow,
blob-filtered, sparse clones of the GitHub mirrors, each verified against
its pinned commit. Run it once after cloning (about 10 s and 35 MB). It
is idempotent. The pins
live in the script, and this table and `ref/README.md` describe the trees
and change with it.

There are two reference drivers. FreeBSD's copy of Intel's shared code is
the source of ported code. Linux `e1000e` is the main reference for what
the hardware needs and its errata. It is read for behaviour only, and
nothing of it is copied, because its license (GPL-2.0) is incompatible
with ours (CONTRIBUTING.md).

| Name | Repository | Tag | Commit | Paths | License | Role |
| --- | --- | --- | --- | --- | --- | --- |
| `ref/linux` | `github.com/torvalds/linux` | `v7.3` | `c03c1a14507dfaf8b856c2608f9ac216021fc222` | `drivers/net/ethernet/intel/e1000e/` | GPL-2.0 | The main reference for what the hardware needs, errata included. Read for behaviour, never copied. |
| `ref/freebsd` | `github.com/freebsd/freebsd-src` | `release/15.1.0` | `96841ea08dcfa84b954a32dc5ae1a26c28966cf4` | `sys/dev/e1000/` | BSD-3-Clause (Intel's shared code) | The source of ported code. The copied files keep Intel's notice. |
| `ref/qemu` | `github.com/qemu/qemu` | `v11.1.3` | `005c61c0ef6f6ae615283440b4bb7be51b2c6ddd` | `hw/net/e1000e*`, `hw/net/e1000x*`, `hw/net/e1000_regs.h` | GPL-2.0-or-later | What the emulated 82574L does and does not do. Read only, never copied. |

The files that matter most are FreeBSD's `e1000_ich8lan.c`, `e1000_phy.c`,
`e1000_mac.c`, `e1000_82571.c` and `if_em.c`, Linux's
`ich8lan.c`, `phy.c`, `netdev.c` and `82571.c`, and QEMU's
`e1000e_core.c`.

## Intel documents

They are fetched by hand where Intel allows, and not kept in the
repository. Titles and document (order) numbers are as Intel publishes
them, and the revision is the latest one known.

| Title | Number | Covers |
| --- | --- | --- |
| Intel 82579 Gigabit Ethernet PHY Datasheet | 324990 (revision 2.1) | The 82579LM/V PHY: its registers by page, EMI, power states, the LCD configuration. |
| Intel 7 Series / C216 Chipset Family Platform Controller Hub (PCH) Datasheet | 326776 (-003, June 2012) | The PCH, including the GbE LAN controller's PCI configuration, BARs and MAC registers, and the SPI flash and its descriptor. |
| Intel 7 Series / C216 Chipset Family PCH Specification Update | 326777 | The PCH's errata. |
| Intel 82574 GbE Controller Family Datasheet | 317694 (revision 3.4, June 2014) | The 82574L/IT: registers, descriptors, EEPROM, PHY. |
| Intel 82574 GbE Controller Family Specification Update | 320709 | The 82574's errata. |
| PCIe* GbE Controllers Open Source Software Developer's Manual | 316080 (revision 1.8) | The 631xESB/632xESB, 82563EB/82564EB, 82571EB/82572EI and 82573: the e1000e register model the later parts extend. Neither the 82574 nor the PCH is in it. |

## Writing here

Facts are present tense, each with its source: a reference function
("FreeBSD `e1000_ich8lan.c` `e1000_reset_hw_ich8lan`", "Linux
`netdev.c` `e1000e_reset`"), a datasheet section, or a value read on
hardware with the board class named. Sequences are described in our own words, and no text
or code of Linux is copied into the repository. Numbered sections are never renumbered, and a new topic gets
the next number.
