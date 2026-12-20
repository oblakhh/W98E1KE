# W98E1KE: a network driver for Windows 98 SE

Version 0.5.0. This file is README.TXT in the kit. What changed in each
version, and what is known not to work, is in RELNOTES.TXT.

W98E1KE is an NDIS 5.0 network driver for Windows 98 SE for the Intel
82579LM and 82579V Gigabit Ethernet connection of boards with an Intel 6
or 7 Series chipset (for example Q67, Q77, B75, H77), and for the Intel
82574L, the card the QEMU emulator offers as `e1000e`. It is free
software (MIT license), not made or supported by Intel.

## What it supports

| | |
| --- | --- |
| Windows | Windows 98 SE (4.10.2222) only |
| Cards | 82579LM (PCI 8086:1502), 82579V (8086:1503), 82574L (8086:10D3) |
| Tested on | an 82579LM on an Intel Q77 board, and QEMU's 82574L. The 82579V and a real 82574L card use the same code but have not been tested |
| Link | 1000, 100 and 10 Mbit/s full duplex, autonegotiated |
| Protocols | what Windows binds to an adapter. Tested: TCP/IP with DHCP, NetBEUI, Client for Microsoft Networks, File and Printer Sharing |

## The kit

| File | What |
| --- | --- |
| `W98E1KE.SYS` | the driver |
| `W98E1KE.INF` | the installation file |
| `E1KLOG.EXE` | writes the driver's log to a file (Troubleshooting, below) |
| `RESERVE.REG` | reserves memory F0000000-F0000FFF for Intel 7 Series boards (below) |
| `RESFREE.REG` | undoes `RESERVE.REG` |
| `TCPWIN.REG` | a larger TCP receive window for faster downloads (Faster TCP, below) |
| `TCPDEF.REG` | undoes `TCPWIN.REG` |
| `README.TXT` | this file |
| `RELNOTES.TXT` | the release notes |
| `LICENSE.TXT` | the license (MIT) |
| `NOTICE.TXT` | Intel's copyright notice for the code ported from its shared e1000 code (BSD 3-Clause) |

## Before installing: another driver for the card

If the card already has another driver (Device Manager lists it under
Network adapters), install this one over it with Update Driver
(Installing, below) rather than removing the other one first: after a
Remove and a restart Windows finds the card again and installs the old
driver again from its copy of that driver's INF. Remove in Control
Panel > Network the entries of network cards the PC no longer has.

Windows 9x QuickInstall installs a real-mode (NDIS2) driver for the
82579 from its driver library (`C:\DRIVER`, `e1000nd2.inf`). Such a
driver leaves real-mode entries in the adapter's registry key, which
`W98E1KE.INF` deletes when it installs, and Windows may have written a
line `C:\WINDOWS\net start` into `C:\AUTOEXEC.BAT`. Once the old driver
is gone that line stops the start before Windows with "No Ethernet PCI
Adapter Found" or "Serious internal error! Hit any key to continue":
open `C:\AUTOEXEC.BAT` in Notepad and put `REM ` in front of the line.
The Network dialog's OK can write the line again after a change while
real-mode entries are left, so look at `C:\AUTOEXEC.BAT` after each OK until
the installation below is done.

## Installing

1. Copy the folder `W98E1KE` to the PC, for example to `C:\W98E1KE`.
   (The kit comes as a zip file, and Windows 98 cannot open zip files by
   itself: unpack it on another computer or with an unzip program, and
   copy the folder over on a disk or a USB stick.)
2. Control Panel > System > Device Manager. The card is under Other
   devices as "PCI Ethernet Controller" while it has no driver, or under
   Network adapters with another driver. Select it > Properties. The
   General tab may show its hardware ID: `PCI\VEN_8086&DEV_1502` is an
   82579LM, `DEV_1503` an 82579V, `DEV_10D3` an 82574L. Windows 98 SE as
   installed from its CD does not show it, and step 4 lists only the
   model that matches the card anyway.
3. Driver tab > Update Driver > Next > "Display a list of all the
   drivers in a specific location, so you can select the driver you
   want" > Next. For a card under Other devices Windows asks for the
   type of device: Network adapters > Next.
4. Have Disk, enter the folder (`C:\W98E1KE`), OK. Windows lists the
   one model that matches the card, "Intel ... Gigabit Network
   Connection (W98E1KE)": OK, Next ("Location of driver:
   `C:\W98E1KE\W98E1KE.INF`"), and Finish once Windows has copied the
   driver. If the PC had no network yet, Windows adds Client for
   Microsoft Networks and TCP/IP here and copies their files from the
   Windows 98 SE CD: put the CD in when Windows asks (and close the
   CD's own window if it opens).
5. Windows asks to restart: Yes. Device Manager then shows the adapter
   under Network adapters as "This device is working properly", and
   Control Panel > Network lists the adapter and "TCP/IP -> Intel ...
   (W98E1KE)", set to obtain its address by DHCP (TCP/IP > Properties to
   change that). On a PC that had no network before, Windows now asks
   for a network password at every start: OK with an empty password,
   or choose "Windows Logon" as Primary Network Logon in Control Panel >
   Network.

Control Panel > Network > Add > Adapter > Have Disk does not work for
this card: Windows answers "You have selected a Plug and Play adapter.
Please turn off your machine and install the adapter, then turn your
machine on again" and installs nothing. If Windows finds the card on
its own at a start (the Add New Hardware Wizard), point it to the same
folder: Next, "Search for the best driver", Next, "Specify a location"
`C:\W98E1KE`, Next.

## Settings

Control Panel > Network > the adapter > Properties > Advanced. Windows
asks to restart after a change.

- **Link Speed & Duplex**: "Auto Detect" (the default) offers every
  speed to the switch. A speed and duplex, for example "100 Mbps Full
  Duplex", offers only that one: the link is still autonegotiated, so
  the switch's port must stay at "auto". A switch port fixed at a speed
  does not work with the 82579 (RELNOTES.TXT).
- **Interrupt Moderation**: how many interrupts per second the card may
  raise: Off, Low Latency (50000/s, the default), Balanced (20000/s),
  High Throughput (8000/s). Fewer interrupts cost a little latency
  (about 0.04 ms a ping at Balanced) and gain nothing measurable on a
  PC of the 82579's era.
- **Locally Administered Address**: another Ethernet address for the
  card, 12 hex digits, a unicast address (the first byte even, e.g.
  `02...`). Empty uses the card's own.

## Faster TCP

Windows 98 offers every TCP connection a receive window of 8760 bytes:
it lets the other side send only that much before it waits for an
acknowledgement. On a gigabit LAN that, not the card, holds a download
to about 190 Mbit/s. `TCPWIN.REG` raises Windows 98's default receive
window to 64240 bytes (the `DefaultRcvWindow` value of TCP/IP), and the
same downloads then run at about 890 Mbit/s on an Intel Q77 board.
Uploads are not changed (Windows 98's send buffer limits them, at about
370 Mbit/s).

Double-click `TCPWIN.REG`, Yes, OK, and restart Windows. The setting
belongs to Windows' TCP/IP, not to this driver: it applies to every
adapter (a modem's connection too) and stays when the driver is
removed. To undo, merge `TCPDEF.REG` and restart. Programs that choose
their own buffer size are not affected either way.

## Device Manager disable/enable on Intel 7 Series boards

On some Intel 6 and 7 Series boards a chipset device that the BIOS hides
answers at memory F0000000-F0000FFF, and Windows 98 does not know it is
there. At a start Windows keeps the BIOS's addresses for the adapter,
but after the adapter is disabled and enabled again in Device Manager it
may put the adapter's memory there. The driver then does not start the
adapter (no network until Windows restarts), its log has a line `PCI:
BAR0 f0000000 overlaps another device: with our decoding off f0000000
reads ...`, and Device Manager > the adapter > Properties > Resources
shows a Memory Range starting at F0000000.

Reserving that memory once keeps Windows off it:

1. Control Panel > System > Device Manager > Computer (the top entry) >
   Properties > Reserve Resources > Memory > Add.
2. Start value `F0000000`, End value `F0000FFF`, OK, OK, then OK in
   System Properties.
3. Restart Windows.

On another board use the address from your own log line, the one after
"decoding off", and that address + FFF as the end. If the line says more
than one page answers, reserve the adapter's whole range instead, from
the address after "BAR0" to that address + 1FFFF.

`RESERVE.REG` does steps 1 and 2 for F0000000-F0000FFF: double-click it,
Yes, OK, and restart Windows. Windows keeps all reservations
(interrupts, I/O, DMA and memory) in one registry value, which the file
replaces: use it only when all four lists under Reserve Resources are
empty and View Resources > Memory shows no device in F0000000-F0000FFF.
Otherwise use the steps above. To undo, select the range under Reserve
Resources > Memory > Remove, or merge `RESFREE.REG` (it removes every
reservation), and restart.

## No network after MS-DOS mode

After Start > Shut Down > "Restart in MS-DOS mode" and `EXIT` the
network can be gone until the PC is restarted. Device Manager then shows
the adapter with Code 29. The adapter loses its interrupt setting on the
way to MS-DOS mode and back, and Windows can give it a new one only if
IRQ steering works. Its list of chipsets for that ends around 1999.
Restarting the PC instead of typing `EXIT` always brings the network
back.

On a board with the Intel Q77 chipset (the board's manual names it) a
registry entry adds the chipset to that list:

1. Control Panel > System > Device Manager > System devices > PCI bus >
   Properties > IRQ Steering. Tick "Use IRQ Steering", OK, and restart
   Windows. If the tab then says "Could not find IRQ Miniport Data in
   registry", the chipset is missing from the list: go on.
2. Put these lines into a new file in Notepad and save it as
   `C:\STEERON.REG` (Save as type: All Files). `REGEDIT4` is the first
   line, no line starts with a space, the line in brackets stays one
   line, and Enter ends the last one:

       REGEDIT4

       [HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\PCI\IRQMiniports\1E478086]
       "Name"="Intel Q77"
       "Path"="PCIMP.PCI"
       "Instance"=hex:01,00,00,00

3. Double-click the file, Yes, OK, and restart Windows. The message is
   gone from the tab. This was tested with "Get IRQ table using MS
   Specification table" cleared and the other boxes ticked. If the tab
   still reports an error, or a device stops working, set the boxes that
   way and restart.
4. IRQ steering covers every PCI device, so check that sound, graphics,
   USB and the network work, then try MS-DOS mode and `EXIT`.

To undo, start `REGEDIT`, open the key `IRQMiniports` named above and
delete `1E478086` under it, nothing else. Clear "Use IRQ Steering" if it
was clear before, and restart. If Windows does not start, delete the key
in Safe Mode (F8 at the start), which is enough to turn steering off
again. The entry is for the Q77 only and does nothing on another
chipset.

## Troubleshooting

The driver keeps its log in memory. To save it for a bug report, open an
MS-DOS Prompt and run `E1KLOG.EXE` from the kit's folder (here
`C:\W98E1KE`):

    C:\W98E1KE\E1KLOG /c /o C:\E1KLOG.TXT

and send `C:\E1KLOG.TXT` with the report. Lines with `[E]` are errors,
`[W]` warnings. `C:\W98E1KE\E1KLOG /follow 600 /o C:\E1KLOG.TXT` keeps
recording for 10 minutes while a problem is reproduced. Windows' own records are
`C:\WINDOWS\NETLOG.TXT` (the installation) and `C:\BOOTLOG.TXT` (after
F8 at start, "Logged").

- **No link**: the switch's port must autonegotiate (not fixed at a
  speed). The log's `link diag` lines show what each side offered.
- **No network after Device Manager's disable and enable** on a 7 Series
  board: the reservation above.
- **No network after "Restart in MS-DOS mode" and `EXIT`**: "No network
  after MS-DOS mode" above.
- **E1KLOG finds no log** ("no log ring found"): Windows has not loaded
  the driver, so there is no log. Look at the adapter in Device Manager
  and send the code it shows ("Code 29", for example) with the report.
- **The network stalls for seconds or minutes while the disk is busy**,
  or Windows freezes during large transfers: the hard disk runs without
  DMA. On boards whose SATA controller is in IDE mode, Windows 98's own
  IDE driver may run the disk in PIO mode (Device Manager > Disk drives
  > the disk > Settings: DMA unticked or greyed), and its writes then
  starve the network. Install a bus-master IDE driver for the
  controller (for example SweetLow's `ATAPCIBM.INF`), tick DMA, and
  restart.
- **"While initializing device NDIS: Windows protection error"** at the
  start, once networking is installed: a fault of Windows 98 SE's own
  NDIS.VXD on processors faster than about 2.1 GHz, not of this driver.
  Microsoft's article 312108 describes it and its fixed NDIS.VXD.

## Removing

1. Control Panel > Network: select "Intel ... Gigabit Network Connection
   (W98E1KE)", Remove, OK. When Windows asks "Do you want to restart
   your computer now?": **No**.
2. Open an MS-DOS Prompt and delete Windows' copy of the INF (Windows
   names it after the provider and the file) and the driver:

       DEL C:\WINDOWS\INF\OTHER\W98E1KEW98E1KE.INF
       DEL C:\WINDOWS\SYSTEM\W98E1KE.SYS

   Without the first line Windows finds the card at the restart and
   installs this driver again by itself.
3. Restart Windows. The Add New Hardware Wizard finds the card as "PCI
   Ethernet Controller": install another driver there, or Next, Next,
   clear every tick (Windows ticks "Floppy disk drives"), Next
   ("Windows was unable to locate a driver"), Next and Finish, which
   leaves the card under Device Manager's Other devices without a
   driver. Cancel instead makes the
   wizard come back at every start.

`TCPWIN.REG`'s setting and a memory reservation stay. `TCPDEF.REG` and
`RESFREE.REG` (or Reserve Resources) undo them. An entry for IRQ
steering stays too ("No network after MS-DOS mode"), and so do the
network components Windows added with the adapter (Client for Microsoft
Networks, TCP/IP). Before installing a newer version, remove this one.

## License

MIT (LICENSE.TXT). W98E1KE.SYS contains code ported from Intel's shared
e1000 code under the BSD 3-Clause license. Intel's notice is in
NOTICE.TXT.

<!-- kit-end: the kit's README.TXT ends above this line (install/kit.sh) -->

## This folder

`install/` holds what goes into the kit and the script that makes it
(`make kit`, [docs/build.md](../docs/build.md) "`make kit`").

| File | What |
| --- | --- |
| `README.md` | this file. Above the `kit-end` marker it is the kit's `README.TXT` |
| `W98E1KE.INF` | the INF, copied to the kit with CR LF line ends |
| `RESERVE.REG`, `RESFREE.REG` | the memory reservation for F0000000-F0000FFF and its undo (CR LF, `REGEDIT4`). The format of the value: [docs/windows98-ndis.md](../docs/windows98-ndis.md) "Resources" |
| `TCPWIN.REG`, `TCPDEF.REG` | MSTCP's `DefaultRcvWindow` "64240" and its deletion (CR LF, `REGEDIT4`). Why and what it gains: [docs/performance.md](../docs/performance.md) "TCP window" |
| `kit.sh` | builds `build/kit/W98E1KE/` and `build/w98e1ke-<label>.zip`: README.TXT from this file down to the marker (CR LF, the build's label in the version line), the INF and the `.REG` files with CR LF, `W98E1KE.SYS` and `E1KLOG.EXE` from `build/` |
