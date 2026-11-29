# core/

The portable part of W98E1KE: the hardware knowledge and everything
that needs no Windows (docs/design.md "Architecture", direction 4). It is
compiled twice: by the host's gcc for the tests in `core/tests/`, and by
MinGW into `W98E1KE.SYS`. It includes nothing from NDIS. The contracts
are in [design.md](design.md), the hardware facts in
[docs/hw/](../docs/hw/README.md), and the steps for another family of
the e1000e line in [docs/adding-a-nic.md](../docs/adding-a-nic.md).

It holds the OS interface, the descriptor rings (extended receive, legacy
transmit), the receive filter, the link state machine, the statistics,
the PCI power state and BAR check, and both families: the 82574L (QEMU's
`e1000e`) and pch2 (the 82579, ported from Intel's shared code). All of
it is covered by the host tests against register models. The 82574L code
runs in QEMU and the pch2 code on an 82579LM
([docs/testing.md](../docs/testing.md), "Verification status"). Forced
speed and duplex (`ForceLink`) is a known limitation on the 82579
(design.md section 10, "Link modes").

## Files

| File | What |
| --- | --- |
| `e1k.h` | the interface to `ndis/`: `struct e1k_hw`, the family table, rings, filter, link, statistics, results |
| `os.h` | what core/ needs from the OS: register access, PCI configuration space, delays, log, barriers |
| `types.h` | `u8` .. `u64` |
| `regs.h` | the MAC and PHY registers and bits the driver uses, 82574L and PCH |
| `desc.h` | the descriptor formats: extended receive, legacy transmit |
| `pci.c` | the PCI power state: the function into D0 at `MiniportInitialize`, a function reset by D3hot to D0, and the check that no other device decodes inside a BAR |
| `hw.c` | family selection, the register poll with its timeout log, MDIC, the interrupt registers, ITR values, the advertisement of `SpeedDuplex`, `e1k_hw_stop` |
| `rxtx.c` | the receive and transmit rings |
| `filter.c` | `RAR0`, the multicast hash table, `RCTL` from the packet filter |
| `link.c` | the link state machine |
| `stats.c` | the clear-on-read statistics summed into 64 bits |
| `hw/hw.h` | the families' tables, for `hw.c` |
| `hw/82574.c` | the 82574L (QEMU's `e1000e`): reset, MAC address, init, PHY and link set-up |
| `hw/pch2.h` | pch2's registers, timeouts and the functions its files share (BSD-3, Intel's notice) |
| `hw/pch2.c` | the 82579 (pch2): the software flag and `FWSM`, the probe, MAC reset, init, link set-up, link-change work, release (BSD-3, ported) |
| `hw/pch2_phy.c` | the 82579's PHY: MDIC, HV pages, EMI, Kumeran, power-on and LANPHYPC, PHY reset and the post-reset steps, the 82579 workarounds (BSD-3, ported) |
| `hw/pch2_nvm.c` | the 82579's NVM in the platform flash through BAR1, read only (BSD-3, ported) |
| `fmt.c`, `fmt.h` | `fmt_vsnprintf`, `fmt_snprintf`: a small formatter for the log (`%d %i %u %x %X %p %s %c %%`, flags `0` and `-`, width, `l` ignored) |
| `tests/model.c`, `tests/model.h` | the host's `os.h`: a register model of the 82574L, a PCI configuration space with power states, virtual time, a write trace, the log kept |
| `tests/model_pch2.c`, `tests/model_pch2.h` | the pch2 register model behind `model.c`'s family switch, and the host's `os_flash_*` |
| `tests/check.h` | the tests' checks and summary line |
| `tests/test_ring.c` | rings: arithmetic, wrap-around, receive and transmit |
| `tests/test_filter.c` | the MTA hash, the table, `RCTL` modes, `RAR0` |
| `tests/test_82574.c` | the 82574L's sequences in order, their timeouts, the MAC address, the link set-up (the advertisement per `SpeedDuplex`, `ForceLink`), the PCI power-up and the check for another device in a BAR |
| `tests/test_pch2.c` | the 82579's sequences in order, ownership and its timeouts, LANPHYPC, the flash, EEE off, `SECRC`, K1, the advertisement per `SpeedDuplex`, forced speed and duplex (`ForceLink`), halt, a halt and a second start (re-enable), the re-enable onto another device |
| `tests/test_link.c` | the link state machine, the interrupt registers, the statistics |
| `tests/test_fmt.c` | `fmt.c` against the host C library's `snprintf` |

## Build and test

`make test` builds every `tests/test_*.c` into `build/host/`, linked with
all of `core/*.c`, `core/hw/*.c` and the non-test files of `tests/`
(the register model), and runs it. A test prints one summary line and
exits non-zero on a failure (`E1K_TEST_VERBOSE=1` shows the log lines).
`make` compiles `core/*.c` and `core/hw/*.c` into the driver with the
flags of [docs/toolchain.md](../docs/toolchain.md), so code here keeps to
the driver's rules: no C library beyond `<stdarg.h>` and `<stddef.h>`, no
floating point, every variable initialised.
