# W98E1KE: a network driver for Windows 98 SE

W98E1KE (E1KE: Intel's e1000e family) is a native network driver for
Windows 98 SE for the Intel 82579LM and 82579V Gigabit Ethernet
connection of the Intel 6 and 7 Series chipsets (Q67, Q77, B75, H77 and
similar boards), written as an NDIS 5.0 miniport. It also drives the
Intel 82574L, the card QEMU emulates as `e1000e`.

**State: version 0.5.0 (2026-11-29), the first release.** What it
brings and its known limitations: [RELEASE-NOTES.md](RELEASE-NOTES.md).
What may come next: [ROADMAP.md](ROADMAP.md).

## Why this exists

Sandy Bridge and Ivy Bridge boards are an intriguing, if niche, base for
a Windows 98 machine. They are absurdly fast for software of that era,
many boards are still relatively compatible with the DOS heritage, and 
the same machine can also boot Windows XP (Ivy Bridge is the last Intel 
platform with full XP support) or even Windows 7.  
One box for several eras, which counts when space or WAF is short.

The onboard network port was a real gap. Intel never shipped a Windows 98 
driver for the 82579, so the choices so far were an extra PCI network card, 
which takes a slot that a sound card or a Voodoo would rather have, or 
Intel's old DOS (NDIS2) driver run through Windows' real-mode networking, 
which is slow, fragile and stops working whenever Windows rewrites 
`AUTOEXEC.BAT`.

W98E1KE closes that gap with a proper protected-mode driver:

- TCP/IP with Windows 98's own stack: DHCP, web, FTP, the usual tools.
- Windows networking: SMB file and printer sharing, and NetBEUI.
- Network drives in DOS boxes, through Windows.
- 1000, 100 and 10 Mbit/s with autonegotiation.
- Low latency (a ping takes about 0.13 ms on a gigabit LAN) and good
  throughput: about 370 Mbit/s out and 190 Mbit/s in with Windows 98's
  default TCP settings, close to 900 Mbit/s in with the larger TCP
  window the kit offers as a `.REG` file.
- Tested in a ten-hour soak of mixed traffic without a single error.
- A simple kit that installs through Device Manager on a stock Windows 98 SE.

## How it started

The project began as an experiment: could a network driver for a
25-year-old operating system be written today, mostly with an AI coding
assistant, from public documentation and open-source reference code? The
driver was developed first against QEMU's emulated 82574L, a close
relative of the 82579, then on real hardware. The driver passed its tests 
in the VM, and it brought up the 82579 at the first try. The harder part 
turned out to be Windows 98 itself: interrupt handlers that its NDIS 
sometimes runs late, a chipset device that Windows does not know about and 
happily places another card on top of, and disks in PIO mode that stall the 
whole  system. Each of these is documented in [docs/](docs/README.md), with 
the workaround the driver uses.

## Trying it

Download the kit (`w98e1ke-<version>.zip`) from the
[releases](https://github.com/oblakhh/W98E1KE/releases), unpack it 
and follow its `README.TXT` 
([install/README.md](install/README.md) in this repository).

The driver also works in QEMU: give the Windows 98 SE guest
`-device e1000e` as its network card. That is the easiest way to try it
without the hardware.

**Feedback from real hardware is very welcome.** The driver has been
tested on one Intel Q77 board so far. If you run it on another 6 or 7
Series board, please open an
[issue](https://github.com/oblakhh/W98E1KE/issues) with the board, the
chipset, whether it worked, and the log that `E1KLOG.EXE` from the kit
saves (README.TXT explains how).

## For developers

| To | Read |
| --- | --- |
| Understand the design and its principles | [docs/design.md](docs/design.md), then [docs/decisions.md](docs/decisions.md) |
| Build and test | [docs/build.md](docs/build.md), [docs/development.md](docs/development.md), [docs/testing.md](docs/testing.md) |
| Add another NIC of the e1000e family | [docs/adding-a-nic.md](docs/adding-a-nic.md) |
| Tune performance | [docs/performance.md](docs/performance.md) |
| Find any other document | [docs/README.md](docs/README.md), the map |
| Contribute | [CONTRIBUTING.md](CONTRIBUTING.md) |

## License

MIT ([LICENSE](LICENSE)). Code ported from Intel's shared e1000 code
keeps Intel's BSD-3-Clause notice in its files, and [NOTICE](NOTICE)
repeats it for the binaries (the kit carries it as NOTICE.TXT).

## Acknowledgements

This driver stands on the work of others:

- **Intel**, for publishing its shared e1000 code under the BSD license
  and the datasheets of the 82579, the 7 Series chipset and the 82574.
- **FreeBSD**, whose copy of Intel's shared code is the source of the
  ported hardware sequences.
- **The Linux e1000e driver** and its maintainers, a valuable reference
  for how these chips behave in practice and for their errata (no code
  was copied from here).
- **QEMU** and its `e1000e` device model, which made it possible to
  develop the driver before the hardware arrived.
- **MinGW-w64** and **GCC**, the cross toolchain, and **Open Watcom** for
  the DOS rescue tool.
- **Rudolph Loew (rloew)**, whose patches keep Windows 98 running on
  hardware of this generation.
- **Windows 9x QuickInstall** by oerg866, for fast and repeatable Windows
  98 installations in the test VM.
- **Samba**, which still speaks SMB1 for the tests.
- The retro computing community, whose collected knowledge about
  Windows 98 on modern hardware answered many questions along the way.

## About AI assistance

This project was developed with heavy use of an AI coding assistant
(Claude by Anthropic): much of the code, the tests and the documentation
were written by the assistant, in other words vibe-coded. It was not
left to itself, though. A human decided the goals and the design, chose
between the options at every turning point, set up the hardware, and
tested the driver on a real machine and network, from the first start
through cold boots, cable pulls and a ten-hour soak. Every fact in the
documentation comes from a test that actually ran. Treat the driver like
any other hobby project for a retro system: back up your installation
first, and report what you find.
