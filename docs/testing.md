# Testing

How the driver is tested: what counts as evidence, the host tests, the
loop in the VM, the automated network suite, the checks done by hand,
a real PC with an 82579, the kit, and what has been verified. The
set-up (host, VM, the remote agent, a real PC) is in
[development.md](development.md), the tools in
[tools/README.md](../tools/README.md).

Contents:

- What counts as evidence
- Host tests
- The dev loop in the VM
- Installing the driver
- The network suite
- Manual checks
- A real PC
- The kit test
- Verification status

## What counts as evidence

- **The VM proves nothing about the 82579** (design direction 10). A
  result on QEMU's `e1000e` (an 82574L model) is evidence for the
  layers above `core/hw/` only. QEMU's model also leaves out much of a
  real 82574L ([hw/82574.md](hw/82574.md) lists what).
- **A result names its build and its guest.** The build: the label in
  `build/win98/build-label.txt` and the size and date of the installed
  `C:\WINDOWS\SYSTEM\W98E1KE.SYS`, which show that the build under test
  is the one Windows loaded. The guest: the snapshot the run started
  from.
- **Evidence is what the run itself wrote**: the driver's log
  (`$DEBUGCON`, port 0xE9, in the VM, or `E1KLOG.EXE`'s file on a PC),
  `C:\BOOTLOG.TXT`, the agent's output, a screenshot, a registry
  export. Keep them under `tmp/` (gitignored).
- **A clean shutdown is part of every run.** A guest that does not shut
  down, a "Windows protection error", a blue screen or a hang is a
  failed run, whatever the logs said before.
- **Every run starts from a known guest.** Before a test that installs
  or changes something: `tools/vm/stop.sh`, then `qemu-img snapshot -a
  clean "$DISK"`.

## Host tests

`make test` ([build.md](build.md)) runs without Windows: the unit tests
of `core/` against register models of the 82574L and the 82579
(`core/tests/`), the cross-check of `ndis/ndis5.h`, the import audit of
the driver image and of the test programs, the version check, and the
self tests of `hwdump.py` and E1KPM's search. `make tools-test` runs
the host programs of the test network against each other on 127.0.0.1.
The register models hold what was read from the references and seen on
hardware, so a pass says the code does what the model expects, not that
the hardware agrees.

## The dev loop in the VM

    make && tools/vm/cycle.sh

builds, shuts the guest down cleanly, puts the build on `D:\E1K`, boots
with the boot log on and returns when the desktop is up. Then:

    tools/vm/remote.sh ls 'C:\WINDOWS\SYSTEM\W98E1KE.SYS'   # the installed copy
    grep -a 'e1k ' "$VM_DIR/debugcon.log"                   # the driver's log of this boot
    tools/vm/remote.sh get 'C:\BOOTLOG.TXT' tmp/vm/bootlog.txt

- `D:\E1K` holds the new build, but **Windows runs the copy the INF
  installed** in `C:\WINDOWS\SYSTEM`. Nothing copies it by itself.
- A build whose INF has not changed replaces the installed file without
  the INF: `remote.sh put build/win98/W98E1KE.SYS
  'C:\WINDOWS\SYSTEM\W98E1KE.SYS'` while Windows runs (the copy over
  the loaded driver succeeds), then `cycle.sh --no-deploy`. The next
  boot's `DriverEntry` line names the new build.
- NDIS loads the file the driver key's `DeviceVxDs` value names. The
  file's name does not matter to the driver.
- Copy `$DEBUGCON` at once after a boot: QEMU truncates it at its next
  start. The same lines come from the ring with `E1KLOG.EXE /o FILE`
  (CR LF), as on a PC.
- The desktop is up when `remote.sh ps` lists `SYSTRAY.EXE`.

The VM is one shared resource. A session holds `tmp/vm.lock` from the
start of the VM to its clean shutdown and the snapshot it goes back to:

    exec 9> tmp/vm.lock
    flock 9                    # or: flock tmp/vm.lock SCRIPT

`services.sh` closes descriptors 3 to 9 before it starts a service, so
a lock held on a descriptor of 10 or more would stay held by the
services.

## Installing the driver

Through Device Manager, so the driver goes onto the PCI device node
Windows already has ("Other devices > PCI Ethernet Controller", Code
28):

1. `remote.sh run 'C:\WINDOWS\CONTROL.EXE SYSDM.CPL,,1'` opens Device
   Manager.
2. PCI Ethernet Controller > Properties > Driver > Update Driver >
   Next > "Display a list of all the drivers in a specific location" >
   Next > Network adapters > Next > Have Disk > `D:\E1K` > OK.
3. One compatible model is listed, e.g. "Intel 82574L Gigabit Network
   Connection (W98E1KE)": OK, Next. The copy asks for no Windows CD
   when network components are already installed. Wait until the
   hourglass is gone, then Finish (a Finish clicked early is lost).
4. "You must restart your computer": Yes. The install does not load the
   driver, so the log stays empty until that restart. Answering No and
   running `stop.sh` leaves a guest that loads the driver at its next
   boot, a good point for a snapshot.

**Control Panel > Network > Add > Adapter > Have Disk is no way in.**
For an enumerated PCI device Windows answers "You have selected a Plug
and Play adapter ..." and installs nothing.

What to check after the restart:

1. **The installed file** has the build's size.
2. **The boot log.** BOOTLOG.TXT names no NDIS miniport file. NDIS's
   load of the `.SYS` shows as the device's PnP lines: `Loading PNP
   drivers of <model> (PCI\VEN_8086&DEV_...)`, `Loaded PNP drivers of
   ...`, `Starting ...`, and `Started ...` only when the adapter
   initialized.
3. **The driver's log.** In the VM, in this order: `DriverEntry, image
   at ...`, `delay: ... ticks/us`, `NdisMRegisterMiniport (5.0, 96
   bytes): 00000000`, `MiniportInitialize`, `PCI 8086:10d3 ... BAR0
   ...` (equal to `vmctl.py hmp info pci`), the resources (an
   interrupt, BAR0 of 0x20000 bytes, two more memory ranges, an I/O
   range), `BAR0 ... mapped at ..., STATUS ... CTRL ...`, the `up on
   82574 ... ITR 78` line with `DUT_MAC`, and no `[E]` or `[W]` line.
   The `block` line has `+164` equal to `EthFilterDprIndicateReceive`.
4. **Device Manager**: "This device is working properly". An adapter
   the driver refused has a yellow mark and Code 10, and gets no
   `MiniportHalt` line, not even at shutdown: NDIS does not halt an
   adapter it never initialized. A disabled one has Code 22.
5. **Clean shutdown and a second boot** with the same lines.

Removing: Control Panel > Network > the adapter > Remove, OK, restart
No, then delete `C:\WINDOWS\INF\OTHER\W98E1KEW98E1KE.INF` and
`C:\WINDOWS\SYSTEM\W98E1KE.SYS`, then restart. A restart before the
files are gone brings the Add New Hardware Wizard for our model from
the INF's copy.

## The network suite

`tools/vm/netsuite.sh` runs what the agent can drive, against the host
services of the test network ([development.md](development.md), "The
test network"). It needs the VM at the desktop with the driver
installed and `make tools` for `NETTEST.EXE`. It starts the services
when they are not running.

    tools/vm/netsuite.sh                       # dhcp, ping, http, ftp, smb, nettest
    tools/vm/netsuite.sh --steps dhcp,ping,http --size 8 --ping-count 100
    tools/vm/netsuite.sh --steps soak --soak 60

| Step | What runs in the guest | Passes when |
| --- | --- | --- |
| `dhcp` | `WINIPCFG /ALL /BATCH` | the adapter with the card's MAC has a lease in the subnet from the DHCP server, DHCP enabled. That address is the `-b` of the later steps |
| `ping` | `PING -n 1000 -w 1000` to the gateway (about 17 minutes) | 1,000 sent, 0 lost |
| `http` | `NETTEST get /TESTDATA.BIN` | status 200, the file's size and CRC-32 |
| `ftp` | `FTP -n -s:` with `user`, `binary`, a `get` and a `put` to `UP/`, then `NETTEST sum` | the guest's copy and the upload have the file's size and CRC-32 |
| `smb` | `C:\WINDOWS\LMHOSTS` with a `#PRE` entry, `NBTSTAT -R`, `NET USE Z: \\E1KHOST\SUITE`, `COPY /B` both ways, `NET USE Z: /DELETE`, `NETTEST sum` | both copies have the file's size and CRC-32 |
| `nettest` | `NETTEST up` and `down` of the file's size, `rtt` with 1,000 UDP probes, bound to the lease | every byte as sent, no probe lost. Throughput and round trips are recorded, not judged |
| `ie` (not in the default set) | Internet Explorer on the services' page, a Shift key, a screenshot after 20 s | not judged: `ie.png` is for the record |
| `soak` | `--soak MIN`: rounds of http, ftp, smb and nettest down and up (half the file), with a `PING` and a `NETTEST rtt` (a probe every 100 ms) in the background | every transfer checks out, no ping and no probe lost |

Modes and options (`netsuite.sh --help` lists them all):

- `--net dut` (default): the VM's `e1000e`, services at 10.0.3.4,
  gateway 10.0.3.2. `--net ctl`: the control card, to try the tools
  without the driver. `--net lan`: a real PC on a LAN, "The suite on a
  LAN" below.
- `--size MB` (the test file, default 100), `--ping-count`,
  `--rtt-count`, `--out DIR`, `--no-services`, `--no-smb` (the soak
  without SMB).
- The addresses: `--services`, `--target`, `--mac`, `--dhcp-server
  IP|any`, `--subnet`, `--smb-name`, `--http-port`, `--ftp-port`,
  `--nettest-port`, `--agent HOST[:PORT]`. Each has a variable
  (`SUITE_SERVICES`, `SUITE_TARGET`, `SUITE_MAC`, `SUITE_DHCP_SERVER`,
  `SUITE_SUBNET`, `SUITE_SMB_NAME`, `SUITE_HTTP_PORT`, `SUITE_FTP_PORT`,
  `SUITE_NETTEST_PORT`, `SUITE_AGENT`, also `SUITE_NET`,
  `SUITE_SERVICES_BIND`, `SUITE_NO_SERVICES`, `SUITE_NO_SMB`) for a
  `--config FILE`. Options after `--config` override the file.

Results go to `tmp/vm/suite/<date>-<time>-<net>/`: a log per step, the
driver's log, and `summary.txt` with a `suite start=...` line, the
build label and the installed driver, one line per step and the last
line `suite result=ok|fail`. The exit code is 0 when every step
passed. The suite deletes and makes `C:\SUITE` again at every start.

What to know when reading results:

- Only `http` and `nettest` measure the network. The speed of a step
  that writes to `C:` (`ftp`, `smb`) varies with the guest's disk
  cache, by a factor of ten between runs. Allow minutes per 100 MiB for
  them in a VM.
- Without DMA for the disk, write-back starves the network for minutes
  whatever the card ([performance.md](performance.md), "Disk"). Pings
  and UDP probes keep arriving meanwhile, so it is not the receive
  path. `ftpd.py` and `nettest.py` wait 600 s for a stalled peer for
  this reason.
- VM rates swing with the host's load, not the driver: `http` at 280 to
  347 Mbit/s on an idle host, 82 to 99 with every host CPU busy.
- Windows 98's `PING` reports whole milliseconds. Round trips below a
  millisecond come from `NETTEST rtt` or from a ping by the host.
- A `result=fail` is not always the driver's: a single UDP probe lost
  while Windows takes in a full-rate download (the probe is a Winsock
  program), the background `PING` and `rtt` files of a very long soak
  not written in time, services restarted by someone else. Read the
  step's log.

## Manual checks

Done by hand with screenshots, in the VM or on a PC. The hidden
registry switches named here are string values in the driver's key
(`HKLM\System\CurrentControlSet\Services\Class\Net\000N`), set with a
`.REG` file and `REGEDIT /s`, described in
[ndis/design.md](../ndis/design.md) section 8. They are read at every
`MiniportInitialize`, so set each back to "0" or delete it afterwards
(a line `"Name"=-` deletes a value, `[-KEY]` a key). With any of them
set the log has one `W` line `hidden registry switches set: ...`.

### Internet Explorer

`netsuite.sh --steps dhcp,ie`, or Start > Run `iexplore
http://10.0.3.4/`. The page "W98E1KE network suite" shows the test
file's size and CRC-32. The first start of Internet Explorer opens the
Internet Connection Wizard. The `ie` step marks it completed first
(`HKCU\Software\Microsoft\Internet Connection Wizard`, `Completed`).

### NetBEUI beside TCP/IP

QEMU's user network carries IP only, so the VM shows that the driver
serves a second protocol, not a NetBEUI conversation.

1. Control Panel > Network > Add > Protocol > Microsoft > NetBEUI.
   Windows binds it to every adapter, the Dial-Up Adapter included.
2. Start the VM with `VM_DUT_PCAP=$PWD/tmp/vm/dut.pcap`. The pcap takes
   every frame (hundreds of MB with the suite running). `tcpdump -r
   dut.pcap -nn -e 'not ip and not arp'` shows NetBEUI's frames: at
   boot twelve 802.3 frames (length 47) with LLC SAP 0xF0, UI, to the
   NetBIOS multicast 03:00:00:00:00:01, name claims for the machine,
   the workgroup and the user, three tries each. `NET VIEW \\NOSUCHPC`
   sends six name queries and ends with error 53.
3. `netsuite.sh --steps dhcp,ping,http,smb --ping-count 100` passes
   with NetBEUI bound.
4. The driver's log shows what each protocol set: `packet filter
   00000003` (directed, multicast) with one multicast address for
   NetBEUI, then `0000000b` when TCP/IP adds broadcast, then three
   addresses.

A NetBEUI session needs a real LAN and a second Windows machine with a
share, e.g. the VM with a card on a macvtap
([development.md](development.md), "The VM on the LAN") and only
NetBEUI bound on that card: `NET VIEW`, `NET USE`, a 20 MiB `COPY /B`
each way from each side, `FC /B`. The capture shows 802.3 LLC SAP 0xF0
frames between the two MACs and no IP. A share without a password
comes from the registry: under
`HKLM\Software\Microsoft\Windows\CurrentVersion\Network\LanMan\<NAME>`
the values `Flags`=dword:192 (full access), `Type`=dword:0, `Path`,
`Remark`, and empty `Parm1enc` and `Parm2enc`, then a restart.

**Real-mode networking.** Windows 98 sets up real-mode networking as
soon as NetBEUI is bound to an adapter whose driver key offers an NDIS2
interface (`Ndi\Interfaces` `Upper` = `ndis2`, an `NDIS\NDIS2` key):
real-mode NetBEUI in `C:\WINDOWS\PROTOCOL.INI`, `LoadRMDrivers` 1 under
`HKLM\Software\Microsoft\Windows\CurrentVersion\Network\Real Mode Net`,
and `C:\WINDOWS\net start` as the first line of `C:\AUTOEXEC.BAT`,
written again at every OK of the Network dialog with a change. Such
keys come from an NDIS2 wrapper INF: the entry of a card the PC no
longer has, or the wrapper's values left in the key our driver was
installed into. A DOS NDIS2 driver that finds no card waits for a key
before Windows starts, and the PC looks dead on the network. Removing
the stale adapter is not enough while a key offers NDIS2.
`W98E1KE.INF` deletes the NDIS2 entries at every install
([windows98-ndis.md](windows98-ndis.md), "The INF"), after which
Windows empties `Real Mode Net` and PROTOCOL.INI's bindings itself.
Check `C:\AUTOEXEC.BAT` after an OK in the Network dialog.

### MS-DOS mode and back

Start > Shut Down > "Restart in MS-DOS mode", then `EXIT` at the prompt.
The log of the new start has the `up on` line with other BARs than after
a boot, and `netsuite.sh --steps dhcp,ping --ping-count 100` passes. An
adapter with problem 29 was given no interrupt, and `E1KLOG.EXE` then
finds no log ([windows98-ndis.md](windows98-ndis.md), "The return from
MS-DOS mode"). The VM shows the failure only with IRQ steering off
(bit 1 of `Options` clear) and the interrupt line register set to 0 at
the prompt.

### Disable and enable, a forced reset

1. **Disable**: Device Manager > the adapter > Properties > "Disable in
   this hardware profile". Windows asks for no restart. The log has
   `shutdown: controller stopped` (NDIS calls the shutdown handler
   first), `MiniportHalt` with the counters and the `statistics OIDs`
   line. `DEVCYCL.EXE` (tools/README.md) does both steps without hands
   at the PC.
2. **Enable**: the box cleared. The log has a new `MiniportInitialize`,
   and `netsuite.sh --steps dhcp,ping --ping-count 100` passes without
   a restart. Windows may give BAR0 a new address. On a board with a
   hidden device in the PCI hole it can land there, and the driver
   refuses it with two `E` lines unless the range is reserved
   ([windows98-ndis.md](windows98-ndis.md), "Resources").
3. **A forced reset**: `DebugResetAfter` = N makes the N-th
   `MiniportCheckForHang` (2 N s after the start) return TRUE once. The
   log has `DebugResetAfter ... force a reset`, `MiniportReset (1)` and
   the link coming back, and `netsuite.sh --steps ping,http
   --ping-count 100` passes right after.
4. **A reset with sends pending**: `DebugHoldTx` = N holds the driver's
   sends from 2 N s after the start. With a `NETTEST up` running the
   hang check reports `transmit hang: K sends pending` 2 to 4 s later
   and `MiniportReset (1): K sends pending` follows. The transfer must
   go on and check out ([windows98-ndis.md](windows98-ndis.md),
   "Reset"). `E1KLOG /c` shows the hang checks so far (`crumbs:
   CheckForHang: N`), to start the traffic in time.
5. **The link away and back**: in the VM `vmctl.py hmp 'set_link dut
   off'`, 10 s, `'set_link dut on'`. On a PC the cable or the switch
   port. The log shows the media state change both ways.
6. **A lost `MiniportHandleInterrupt`**: `DebugLoseDpc` = N makes the
   ISR drop every N-th request. Under traffic the lost-DPC timer runs
   each one 20 to 70 ms later: `W` lines `timer: HandleInterrupt lost
   for N us, run here (K)`, every transfer checks out.
7. **A failed reset**: `DebugFailReset` = N with `DebugResetAfter`
   fails the bring-up of the next N resets. The log has `CheckForHang:
   bring-up retry N after a failed reset` and `the controller is back
   after N retries`, 2 s per retry.

`DebugHoldTx` and `DebugFailReset` never go in through the agent where
the adapter is the agent's only link, without the armed revert below.

### The network in a DOS box

A DOS box reaches the network through Windows.

1. In an MS-DOS Prompt (`remote.sh run 'C:\WINDOWS\COMMAND.COM'`): `NET
   USE Z: \\E1KHOST\SUITE`. A `NET USE` in a DOS box maps the drive for
   all of Windows, and the suite's `smb` step deletes its `Z:` at the
   end.
2. `DIR Z:\`, `COPY Z:\SUITE20M.BIN C:\`, `COPY C:\SUITE20M.BIN
   Z:\UP\DOSCOPY.BIN`, `FC /B` of each copy, and the CRC-32 on the host
   against `share/SUITE20M.SUM`.
3. Windows' TCP/IP keeps working meanwhile: `netsuite.sh --steps
   ping,http --ping-count 100` during step 2. Its `PING` opens a window
   that takes the keyboard focus, so type the `COPY` first.

A DOS box started as `COMMAND.COM /C X.BAT` and a command captured
through `%COMSPEC% /C` are not the same test: only the first makes NDIS
run `MiniportHandleInterrupt` late during a copy to a share
([windows98-ndis.md](windows98-ndis.md), "The miniport lock, the DPC
and timers"). `ECHO.|TIME` lines time the steps of a batch file.

### Trying the tools without the driver

    VM_CTL_SERVICES=1 tools/vm/cycle.sh --no-deploy
    tools/vm/netsuite.sh --net ctl --size 20 --ping-count 30

runs every step over the PCnet (services at 10.0.2.4, SMB name
`E1KCTL`). It proves the tools and the services on Windows 98 and
nothing about the driver.

## A real PC

The PC's set-up is [development.md](development.md), "A real PC".

### The reference dump

Before Windows or the driver touches the 82579, `tools/linux/hwdump.sh`
records under a Linux live system how the BIOS leaves it and how
Linux's `e1000e` runs it. Boot with `modprobe.blacklist=e1000e
iomem=relaxed`, the cable in, then `sudo sh hwdump.sh --out DIR`. It
never writes to the hardware (tools/README.md has every file and what
it leaves out). Check in the tarball:

1. `pci-dev.txt`: 8086:1502 or 1503 at 00:19.0, BAR0 (memory, 128
   KiB), BAR1 (memory), BAR2 (I/O), the interrupt pin.
2. `irq-routing.txt`: a `$PIR` entry for device 0x19, its pin's link
   value, the PIRQ and its IRQ bitmap. A missing entry or an empty
   bitmap means Windows 98 without ACPI cannot route the interrupt.
3. `mmio-bios.txt`: `FWSM` (`FW_VALID` bit 15, `RSPCIPHY` bit 6),
   `EXTCNF_CTRL`, `CTRL`, `CTRL_EXT` (`DRV_LOAD`), `PHY_CTRL`, `FEXTNVM`
   (bit 27), `RAL0`/`RAH0` (`AV` and the address), BAR1's `GFPREG` and
   `HSFSTS` (`FDV`, bit 14).
4. `linux.txt`, `ethtool.txt`, `mii.txt`: the link at 1000 Mbit/s, the
   PHY ID (`PHYSID1` 0154, `PHYSID2` 009x), the EEE state, the NVM
   (word 0x19 and the checksum).

Then, in Windows without the driver: the device is "Other devices >
PCI Ethernet Controller" and has an IRQ on its Resources tab.

### The first start

The driver logs every level all the time. `LogPackets` stays unset (a
line per frame would push the start out of the 64 KiB ring).

1. Put `W98E1KE.SYS`, `W98E1KE.INF` and `E1KLOG.EXE` into `C:\E1K`.
2. Install through Device Manager as above, from `C:\E1K`. At "restart
   your computer?": No.
3. Control Panel > Network: TCP/IP is bound to the new adapter. Set it
   to DHCP, OK, and restart. Press F8 and take "Logged" for a boot log.
4. Collect: `C:\E1K\E1KLOG.EXE /o C:\E1K\E1K.LOG`, `C:\BOOTLOG.TXT`,
   `WINIPCFG /ALL /BATCH C:\E1K\IP.TXT`, a screenshot.

### The lines to expect

In order, from `ndis/init.c` and `core/hw/pch2*.c`:

1. `DriverEntry, image at ...`, `delay: ... ticks/us` (about the CPU's
   clock in MHz), `NdisMRegisterMiniport (5.0, 96 bytes): 00000000`,
   `MiniportInitialize`, the registry lines, `log ring at ... published
   as LogRing`.
2. `PCI 8086:1502 command ... BAR0 ... BAR1 ...` with memory space and
   bus master on (or a `W` line that turned them on). The resources: an
   interrupt level, memory BAR0 of 0x20000 bytes, memory BAR1, an I/O
   range. Then `8086:1502 is an 82579LM (pch2)`, `BAR0 ... mapped at
   ..., STATUS ... CTRL ...`, `BAR1 ... (N bytes) mapped at ...` and
   the shared memory lines.
3. `flash: GFPREG ..., GbE region at ..., N words per bank, HSFSTS ...`
   with bit 14 (`FDV`) set.
4. `pch2 at start: FWSM ... EXTCNF_CTRL ... CTRL ... CTRL_EXT ...
   STATUS ... FEXTNVM ... PHY_CTRL ...`. With the ME disabled `FWSM`
   has bit 15 (`FW_VALID`) clear and no `the ME runs` line follows.
   With bit 6 (`RSPCIPHY`) clear, `PHY reset at start blocked by the
   ME` follows and the driver never resets the PHY.
5. Only if the PHY did not answer: `MDIC error ...` lines, then
   `PHY not accessible (ID ...); trying MDIO slow mode`, then
   `LANPHYPC toggled: CTRL ... FEXTNVM3 08000000`. These `E` lines before the toggle are the
   expected path of a PHY powered down at start, not a failure.
6. `PHY id 01540090 (82579)`. Any other ID is an `E` line and the start
   fails.
7. `NVM checksum ... good` (`D`), or `W` lines for word 0x19 bit 6 or a
   bad sum (the driver goes on with `RAL0`/`RAH0`). Then `PHY
   configuration from the NVM: N entries at word ...` when `FEXTNVM`
   bit 27 is set.
8. With `RAL0`/`RAH0` valid no address line. Otherwise
   `RAR0 ... holds no valid address; reading NVM words 0-2 from the flash`
   and `address ... from the NVM`.
9. `autonegotiation: advertising ...`, `link-up work: 1000 Mbit/s ...,
   HV_M_STATUS ..., TIPG ...`, `link up, 1000 Mbit/s, full duplex
   (STATUS ...)` and `link up after N ms of the link wait` (N 2,400 to
   3,000), or `no link after 5000 ms` (`W`).
10. `W98E1KE ... up on pch2 (8086:1502): MAC, IRQ N, ITR 78,
    speed/duplex 0`. The MAC is the one on the board's label.
11. The packet filter and multicast lines, `receive indication: block
    +0d8 ...`, `first send of ...`.

Every timeout is an `E` or `W` line naming the registers it waited on
(design direction 7).

### If it fails

**Windows comes up but the adapter does not work** (a yellow mark, no
lease): collect the log as above, Device Manager's message and code,
and `REGEDIT /e C:\E1K\NET.REG
"HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Net"`.

**Windows hangs at start, or shows a protection error or a blue
screen**: photograph the screen. If the log matters, follow "After a
hang" before anything else. Otherwise switch off, start with F8 > "Safe
mode" (no network driver loads), Device Manager > the adapter >
"Disable in this hardware profile", restart normally and collect
`C:\BOOTLOG.TXT` and `C:\BOOTLOG.PRV` (the hung boot's log, if Windows
renamed it).

A useful report holds the E1KLOG file, `BOOTLOG.TXT` (and `.PRV`), the
photos, Device Manager's code, the registry export and the hwdump
tarball.

### A revert without the network

Where the agent runs over the adapter under test, nothing that can
take the link away (disable and enable, a speed setting, `DebugHoldTx`,
`DebugFailReset`) goes in without a revert that needs no network. A
reboot through the agent is fine.

`E1KWD.EXE` (tools/README.md) is that revert. The same `.REG` file
that makes the setting adds `"E1KWD"="C:\\E1K\\E1KWD.EXE 300
C:\\E1K\\SPDAUTO.REG"` under
`HKLM\Software\Microsoft\Windows\CurrentVersion\RunServicesOnce`.
Windows runs it once at the next start, before the logon, and deletes
the value. It starts a detached copy and returns at once (an entry
there that does not return holds up the start). The copy deletes
`C:\E1K\OK.FLG` and waits 300 s for the flag to appear again: the host
puts it through the agent once the PC answers. If it does not appear,
the copy saves the driver's log (`C:\E1K\WDE1K.LOG`), merges the revert
`.REG` with `REGEDIT /s` and restarts Windows. With a setting that gets
no link the PC answers again about 355 s after the restart request.

The steps for a setting:

1. Put `E1KWD.EXE`, `E1KLOG.EXE` and a revert file into `C:\E1K`, e.g.
   `SPDAUTO.REG` with `"SpeedDuplex"="0"` and `"ForceLink"="0"` for the
   driver key.
2. Merge the setting's `.REG` (with the `RunServicesOnce` line) and
   `remote.sh reboot`.
3. When `remote.sh ping` answers: `remote.sh put` any file as
   `C:\E1K\OK.FLG`, until `C:\E1K\E1KWD.LOG` says `OK.FLG there`.

The revert by hand at the PC: F8 > "Command prompt only", `REGEDIT
C:\E1K\SPDAUTO.REG`. The real-mode part of Windows 98's `REGEDIT.EXE`
imports a file given as its argument.

### The suite on a LAN

`netsuite.sh --net lan` runs the same steps against a PC on a real LAN:
the services bound to the host's LAN address (`services.sh` with
`VM_SVC_BIND` and `SVC_NET=lan`, started by the suite), FTP's active
mode connecting to the PC directly, and the driver's log fetched with
`E1KLOG.EXE` (`e1k.log` in the results). The addresses go into a file
kept out of the repository:

    # tmp/suite-lan.conf
    SUITE_NET=lan
    SUITE_SERVICES=192.168.1.10      # the host's LAN address (the services, SMB as E1KHOST)
    SUITE_TARGET=192.168.1.10        # the ping target and the nettest server
    SUITE_MAC=00:1b:21:12:34:56      # the adapter's address, to find its lease in WINIPCFG
    SUITE_DHCP_SERVER=192.168.1.1    # the LAN's DHCP server (any: not checked)
    SUITE_FTP_PORT=13021             # no port 21 needed on the host
    SUITE_HTTP_PORT=13080            # no port 80 needed
    SUITE_AGENT=192.168.1.20:9898    # RCAGENT on the PC

    tools/vm/netsuite.sh --config tmp/suite-lan.conf
    tools/vm/netsuite.sh --config tmp/suite-lan.conf --steps soak --soak 60

- **The services have no authentication.** Bind them only on a test LAN
  and stop them afterwards (`SVC_NET=lan VM_SVC_BIND=ADDR
  tools/vm/services.sh stop`). The LAN set keeps its files and state in
  `$OUT/svc-ADDR` and runs beside the VM's set on 127.0.0.1.
- The host's firewall must let the PC reach ports 13021, 13050-13053,
  13080, 13101 (TCP and UDP) and 13139, and let `ftpd.py` connect out
  to the PC.
- **Port 139.** Windows 98's `NET USE` connects to TCP port 139 and to
  no other, while the services' `smbd` listens on 13139 as the user. A
  redirect on the LAN interface, as root, for the test:

      sudo iptables -t nat -I PREROUTING -i IF -p tcp --dport 139 -j REDIRECT --to-ports 13139
      sudo iptables -t nat -D PREROUTING -i IF -p tcp --dport 139 -j REDIRECT --to-ports 13139

  Without it `NET USE` reaches the host's own Samba, if any, and ends
  with "Error 58". `--no-smb` leaves SMB out of the soak instead.
  `smbd` binds only to an address an interface has.
- Long runs: start `E1KLOG.EXE /follow SECS /o FILE` on the PC before
  the step, since the ring holds only the last 64 KiB.

The items a real board adds to the VM's:

- **Link at 1000, 100 and 10 Mbit/s.** Advanced > Link Speed & Duplex
  (`SpeedDuplex` 5, 4, 3, 2, 1) restricts what the driver advertises,
  so the switch port stays at autonegotiation
  ([core/design.md](../core/design.md) section 10, "Link modes"). A
  partner can be limited the same way (`ethtool -s IF advertise 0x008`
  for 100 full). Each setting goes in with the revert armed. The log
  has `autonegotiation (speed/duplex n, modes m): advertising ...` and
  `link up, N Mbit/s, ... duplex`, or `link diag` lines with PHY
  registers 0.4, 0.9 and the partner's 0.5 when there is no link. Half
  duplex needs a switch port or partner that offers it.
- **Link drops**: the cable pulled for 5 s and plugged back 20 times,
  or the switch port set down and up. The log has 20 `link down` and 20
  `link up` lines and no `E` line, and 1,000 pings pass afterwards.
- **Cold and warm boots**: three of each, with the start's lines, a
  lease and 100 pings after each.
- **A board of one's own**: whether a hidden device answers in the PCI
  hole, read-only, with `PCISCAN.EXE`, `DPMIMAP.EXE` and `PEEK.EXE`
  (tools/README.md). Anything but all ones or 0 where no BAR is is a
  range to reserve ([windows98-ndis.md](windows98-ndis.md),
  "Resources").

### After a hang

When the PC stops answering altogether, the driver's log and its
breadcrumbs ([ndis/design.md](../ndis/design.md) section 13) are still
in RAM. The reset button keeps RAM. Switching off loses it, and so
does starting Windows.

1. Photograph the screen. Note whether Num Lock and Caps Lock still
   switch their LEDs and whether the mouse pointer moves.
2. Press the **reset button** (not the power button).
3. Press **F8** at start, then **5** ("Command prompt only").
4. Run `C:\E1K\E1KPM.EXE`. It prints a line per pass and a dot per 64
   MiB, and writes `C:\E1KPM.TXT`. It decodes only the breadcrumb
   layout it was built with, so it must be the tool built with the
   installed driver. A hang during a shutdown is in the driver that
   ran, not in one just copied to the disk.
5. Start Windows normally. ScanDisk runs first.

Reading the report:

- `e1kpm: N breadcrumb blocks found` and `the newest is at ...`. With 0
  blocks the BIOS cleared RAM or the driver never ran.
- `piece N ... page ...` for every piece of the ring. A piece not found
  shows as `[...]` in the text.
- The log ring up to the hang.
- The `crumbs:` lines: `main context` and `ISR` say where each was last
  and how long before the newest time stamp. The counters tell a storm
  (`while masked` in the millions) from a stuck handler (a place
  without its "done", `in delay_us`, the last register).
- The PCI functions with their interrupt lines.

The procedure can be tried in the VM with `vmctl.py hmp system_reset`
in place of the button (QEMU keeps RAM across it): the ring comes back
equal to the port 0xE9 log.

## The kit test

The kit, and nothing else, installs on a Windows 98 SE without the
driver by its own `README.TXT`. Every step follows the README
literally, as a user would. Where the text and Windows disagree, fix
the README and run again from the clean snapshot.

1. `make && make tools && make kit && make test`. With the VM off and
   at the clean snapshot, unpack the zip, remove `D:\E1K` (`mdeltree -i
   "$TRANSFER_MT" ::/E1K`) and copy the kit's folder to D: (`mcopy -s -m
   -i "$TRANSFER_MT" .../W98E1KE ::/`), so that nothing but the kit is
   on the disk. `deploy.sh` makes `D:\E1K` again afterwards.
2. `cycle.sh --no-deploy`, then the README's steps: copy the folder to
   `C:\W98E1KE`, install through Device Manager, restart.
3. Check: `DriverEntry` and `up on 82574 ... ITR 78`, no `[E]` or `[W]`
   line. Device Manager says "working properly", the Driver tab names
   the provider and Driver File Details the version resource. Network
   lists the adapter and its TCP/IP binding, the Advanced tab the three
   settings with Low Latency as the default.
   `C:\WINDOWS\INF\OTHER\W98E1KEW98E1KE.INF` and
   `C:\WINDOWS\SYSTEM\W98E1KE.SYS` exist, `C:\AUTOEXEC.BAT` is
   unchanged.
4. `netsuite.sh --steps dhcp,ping,http --size 8 --ping-count 100`.
5. The README's Troubleshooting: `E1KLOG /c /o FILE` and `E1KLOG
   /follow 10 /o FILE` in an MS-DOS Prompt.
6. The `.REG` files by double-click: `TCPWIN.REG` gives
   `"DefaultRcvWindow"="64240"` under `MSTCP`, `RESERVE.REG` a
   `ForcedConfig` with F0000000-F0000FFF under
   `HKLM\Enum\HTREE\RESERVED`, `RESFREE.REG` the empty list. Restart,
   the driver is up again.
7. The README's Removing, literally. The next start's wizard names "PCI
   Ethernet Controller" (not our model), and the log has no new
   `DriverEntry`.

**The strict variant** runs on a Windows 98 SE installed from its CD
with nothing added ([development.md](development.md), "A VM installed
from the CD"), the adapter its only card. There is no agent: the
monitor's keyboard drives it, the kit comes on a floppy image
(`mkfs.fat -C -n W98E1KE kit.img 1440`, `mcopy -s`,
`STOCK_FDA=kit.img`), and files are read off the disk with the VM off.
It exercises what a prepared guest cannot:

- Installing the adapter makes Windows add Client for Microsoft
  Networks and TCP/IP and take their files from its CD ("Please insert
  the disk labeled 'Windows 98 Second Edition CD-ROM'" with an empty
  drive, `STOCK_CD=none`).
- With no network component before, Client for Microsoft Networks
  becomes the primary logon and every start asks "Enter Network
  Password".
- The device's General tab may show no hardware ID, and the hardware
  wizard ticks "Floppy disk drives" by default.

## Verification status

What has run and passed. The 82574L column is evidence for the layers
above `core/hw/` only.

| Item | 82574L in QEMU | 82579LM on an Intel Q77 board with the ME disabled |
| --- | --- | --- |
| Install by the INF, start, clean shutdown | yes | yes |
| 1,000 pings | 0 lost | 0 lost |
| FTP, SMB and HTTP transfers of 100 MiB, `NETTEST` both ways | all CRCs equal | all CRCs equal |
| Soak with mixed traffic | 1 h: 65 transfers good, 3,600 pings and 36,000 UDP probes, 0 lost | 10 h: 4,375 transfers of 100 MiB all good, no reset, no link change, no `E` line, `RXO` 0, every interrupt claimed |
| Link speeds | (model) | 1000, 100 and 10 Mbit/s full duplex, one mode advertised each |
| Link drops | off and on through the monitor | 20, ping back 3.0 to 4.1 s after each |
| Boots | every run | 3 cold, 8 warm |
| Forced reset, reset with sends pending | traffic passes after each | traffic passes, a 4 GB upload checks out across a reset with 46 sends pending |
| Lost-DPC recovery, failed-reset retry | yes (debug switches) | late DPCs run by the 50 ms timer |
| Disable and enable | yes, BAR0 moved | 3 cycles with the memory reservation |
| MS-DOS mode and back | yes, BARs moved | yes, with the Q77's entry for IRQ steering. Without it problem 29 |
| NetBEUI | bound beside TCP/IP, frames captured | a NetBEUI-only session with a second Windows machine, 20 MiB each way from each side |
| DOS box on a mapped drive | copies equal | copies equal |
| Statistics OIDs against the MAC's counters | equal | not read after a long run |
| Kit install and removal by its README | on a prepared guest and on a CD-installed Windows 98 SE, with and without prior network components | not run from the kit |

On that board the ME is disabled (`FWSM` 60000040), the PHY answers at
once at every start, and the link comes up at 1000 Mbit/s full duplex
2.4 to 3.0 s into the 5 s wait. The numbers are in
[performance.md](performance.md).

Not verified: any other board or family member (the 82579V, a real
82574L), a running management engine, a PHY powered down at start, the
NVM address path, half duplex, a forced link, physical cable pulls
(the drops were the switch port set down and up), a soak of 24 h,
`E1KPM.EXE` after a real hang with the driver running. These and the
other open items are in [ROADMAP.md](../ROADMAP.md).
