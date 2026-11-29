# W98E1KE release notes

W98E1KE is an NDIS 5.0 network driver for Windows 98 SE for the Intel
82579LM and 82579V (Intel 6 and 7 Series chipsets) and the Intel 82574L
(QEMU's `e1000e`). This file lists what each version brings, newest
first. In the kit it is `RELNOTES.TXT`, next to `README.TXT`, which says
how to install the driver.

## W98E1KE 0.5.0 (2026-11-29)

The first release: a working network driver for the Gigabit Ethernet
connection of Intel 6 and 7 Series boards under Windows 98 SE.

Supported hardware:

- The Intel 82579LM and 82579V (PCI 8086:1502 and 8086:1503), the LAN
  connection of boards with an Intel 6 or 7 Series chipset, for example
  Q67, Q77, B75 and H77 boards.
- The Intel 82574L (8086:10D3), the card QEMU emulates as `e1000e`, for
  testing in a virtual machine.
- Windows 98 SE (4.10.2222) only.

What it does:

- Runs as an NDIS 5.0 miniport with what Windows binds to an adapter:
  TCP/IP with DHCP, NetBEUI, Client for Microsoft Networks and File and
  Printer Sharing, mapped drives also from MS-DOS Prompts.
- Links at 1000, 100 and 10 Mbit/s full duplex, autonegotiated. Cable
  pulls, restarts and cold boots recover the link by themselves.
- Advanced settings: Link Speed & Duplex (Auto, or one speed and duplex
  advertised with autonegotiation kept on), Interrupt Moderation (Off,
  Low Latency as the default, Balanced, High Throughput) and Locally
  Administered Address.
- Shares the 82579 with the management engine as Intel's shared code does,
  and never writes the NVM.
- Recovers from a hang: a transmit that stops makes NDIS reset the
  adapter, and an interrupt whose handler NDIS did not run is handled by
  a 50 ms timer.
- Disable and enable in Device Manager work. On Intel 7 Series boards
  with a hidden chipset device at F0000000 the driver refuses an address
  that another device answers at, and the kit's `RESERVE.REG` keeps
  Windows off that range.
- Installs over a real-mode (NDIS2) driver's registry key, such as
  Windows 9x QuickInstall's 82579 wrapper, and removes that driver's
  entries from the key.
- Keeps a log in memory, which `E1KLOG.EXE` in the kit writes to a file.

Measured on an 82579LM (an Intel Q77 board with the management engine
disabled) against a gigabit switch:

- Ten hours of mixed HTTP, FTP, SMB and TCP traffic: 4,375 transfers of
  100 MiB, every one checked, and no error in the driver's log.
- A ping round trip of about 0.13 ms from another PC on the switch.
  1,000 pings lose none.
- TCP at about 370 Mbit/s out and 190 in with Windows 98's default
  settings. The receive side is held back by Windows 98's small TCP
  window: with the kit's `TCPWIN.REG` downloads reach about 890 Mbit/s,
  and a program that asks for 64 KiB socket buffers gets about 900 both
  ways.
- The link back 3 to 4 s after each of 20 cable pulls, and after every
  warm and cold boot.

The 82574L is tested in QEMU only. The kit's installation and removal
by `README.TXT` are tested in QEMU on a Windows 98 SE installed from its
CD with nothing added.

Installing: unpack the zip and follow `README.TXT` ("Installing"). It
also covers a card that already has another driver, the settings, the
memory reservation for Intel 7 Series boards, faster TCP, troubleshooting
and removal.

The kit: `W98E1KE.SYS` (the driver), `W98E1KE.INF`, `E1KLOG.EXE` (the
log tool), `RESERVE.REG` and `RESFREE.REG` (the memory reservation and
its undo), `TCPWIN.REG` and `TCPDEF.REG` (the larger TCP receive window
and its undo), `README.TXT`, `RELNOTES.TXT` (this file), `LICENSE.TXT`
(MIT) and `NOTICE.TXT` (Intel's BSD notice for the code ported from its
shared e1000 code).

Known limitations:

- Half duplex is untested: against a switch that offers only full
  duplex, the half-duplex settings get no link.
- A switch port with a fixed speed (autonegotiation off) does not work
  with the 82579: the card links by parallel detection at half duplex and
  passes no traffic. Keep the switch port at autonegotiation.
- With the hard disk in PIO mode (no DMA, common with Windows 98's own
  IDE driver on a SATA controller in IDE mode) disk writes starve the
  network for seconds to minutes. A bus-master IDE driver with DMA on
  avoids it (`README.TXT`, "Troubleshooting").
- Not tested: the 82579V, a real 82574L card, more than one adapter.
  Not supported: Wake-on-LAN, jumbo frames, VLAN tagging, Windows 95,
  98 first edition and ME.
- On processors faster than about 2.1 GHz an unpatched Windows 98 SE
  can stop at the start with "While initializing device NDIS: Windows
  protection error" once networking is installed. This is a fault of
  Windows' own NDIS.VXD, not of this driver, and Microsoft's article
  312108 describes it and its fixed NDIS.VXD (`README.TXT`,
  "Troubleshooting"). It was not seen in QEMU.
- A start with one of the driver's hidden test switches set in the
  registry logs a `W` line naming it (`hidden registry switches set:
  ...`). Such switches are for development only.
