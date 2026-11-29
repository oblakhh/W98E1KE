# Development set-up

How to build a test set-up of your own: the host, a Windows 98 SE VM
under QEMU with the scripts of `tools/vm/`, and a real PC with an 82579.
The test procedures that use it are in [testing.md](testing.md),
the build in [build.md](build.md), the tools in
[tools/README.md](../tools/README.md).

Contents:

- What a set-up needs
- Host packages
- The Windows 98 SE VM
- A real PC

## What a set-up needs

- A Linux PC with KVM (`/dev/kvm` readable and writable by the user,
  e.g. through group `kvm`).
- QEMU with the `pcnet` and `e1000e` devices. Any current
  `qemu-system-x86` will do.
- A Windows 98 SE installation as a disk image, made from your own
  media. It is not part of the repository. It is a licensed Windows
  installation: keep it private, on your own machine.
- [RCAGENT](https://github.com/oblakhh/RCAGENT), an open-source
  remote-control agent for Windows 98. The test tooling uses it to run
  commands, copy files and take screenshots in the guest and on a real
  PC. A checkout next to this repository (or `RCAGENT_DIR`) with its
  agent built, and a token for it.
- The build's own requirements ([build.md](build.md)).
- Optionally a real PC with an 82579. The VM's card is an 82574L model,
  so the VM proves nothing below `core/hw/` for the 82579.

## Host packages

On Debian or Ubuntu:

    sudo apt install qemu-system-x86 qemu-utils mtools dosfstools fdisk python3 iproute2 samba socat

| Package | For |
| --- | --- |
| `qemu-system-x86`, `qemu-utils` | the VM, and `qemu-img` for the disks and offline snapshots |
| `mtools` | reading and writing the FAT32 file systems of the disks from the host (`mcopy -i image@@1M`) |
| `dosfstools`, `fdisk` | `mkfs.fat` and `sfdisk` for the transfer disk |
| `python3` | `vmctl.py`, RCAGENT's client, the host services |
| `iproute2` | `ss`: `run-win98.sh` checks that the agent's host port is free |
| `samba` | `smbd` for the test network's SMB server. Only the binary is used, so the system's own Samba service may stay disabled |
| `socat` | the per-connection relay of the test network's forwards |

## The Windows 98 SE VM

Plain QEMU started by a script (`tools/vm/run-win98.sh`), no libvirt,
driven headless through QEMU's monitor and, once Windows runs, through
RCAGENT. One vCPU, 256 MB, QEMU's standard VGA, two network cards: a
PCnet for control and QEMU's `e1000e` (an 82574L, PCI 8086:10D3,
subsystem 8086:0000) as the device under test. Each sits on its own
user network, so a driver that breaks its card does not cut the VM off
from the host.

### Configuration: vm.conf

`tools/vm/vm.conf` is sourced by every script. The `VM_` variables come
from the environment when set.

| Variable | Default | What |
| --- | --- | --- |
| `VM_DIR` | `$HOME/win98-w98e1ke` | where the VM's files live |
| `BASE` | `$VM_DIR/base.qcow2` (`VM_BASE`) | the Windows 98 SE installation `make-vm.sh` copies, only read |
| `DISK` | `$VM_DIR/w98e1ke.qcow2` (`VM_DISK`) | C: |
| `TRANSFER`, `TRANSFER_MT` | `$VM_DIR/transfer.img`, `$TRANSFER@@1M` | D:, and its mtools address |
| `SERIAL`, `DEBUGCON`, `MON` | `serial.log`, `debugcon.log`, `mon.sock` in `$VM_DIR` | COM1, port 0xE9, QEMU's HMP monitor |
| `MEM` | 256 (`VM_MEM`) | MB |
| `VM_CPU` | `pentium3,+sse2` | the guest CPU: a P6 core with SSE2, the target's CPU class |
| `AGENT_PORT` | 9899 (`VM_AGENT_PORT`) | the host port on 127.0.0.1 forwarded to the guest's RCAGENT (TCP 9898) |
| `AGENT_HOST` | 127.0.0.1 (`VM_AGENT_HOST`) | where the scripts find the agent: the VM's forward, or a real PC's address (with `VM_AGENT_PORT=9898`) |
| `DUT_MAC` | `52:54:00:e1:00:01` (`VM_DUT_MAC`) | the `e1000e`'s MAC address |
| `DEPLOY` | `tools/vm/deploy` | where `deploy.sh` stages the build (gitignored) |
| `OUT` | `tmp/vm` (`VM_OUT`) | logs and screenshots of the scripts (gitignored) |
| `RCAGENT_DIR` | a checkout named `rcagent` next to the repository | the agent's build and its client `host/rcremote.py` |
| `RCAGENT_KEY_FILE` | `$HOME/.config/rcagent/rcagent.key` | the agent's token, outside any repository |
| `SVC_BASE` | 13000 (`VM_SVC_BASE`) | the test network's services listen at `SVC_BASE` + n |
| `SVC_BIND` | 127.0.0.1 (`VM_SVC_BIND`) | the host address the services listen on. Another one only with `SVC_NET=lan`, for a real PC on a LAN |
| `SVC_ROOT`, `SVC_DIR` | `$OUT`, `$OUT/services` | the served files, and the services' configuration, logs and pid files |
| `SVC_GUEST` | 10.0.3.4 | the services' address on the `e1000e`'s network |
| `SMB_PORT`, `FTP_PORT`, `FTP_PASV`, `HTTP_PORT`, `NETTEST_PORT` | 13139, 13021, 13050-13053, 13080, 13101 | the services' host ports |

The scripts find this VM's QEMU by its disk's path (`pgrep -f
"qemu-system.*file=$DISK"`) and never touch another QEMU.

### The disks

**The base image** is a Windows 98 SE installation you made: install
Windows 98 SE from your own media (the original CD, or e.g. Windows 9x
QuickInstall) into a qcow2 image at `$BASE`. `make-vm.sh` expects one
FAT32 partition at 1 MiB. A disk partitioned by Windows' own Setup
starts at sector 63 instead (mtools offset 32256) and does not fit
without changing the scripts' offset. The guest set-up below wants a
display driver for QEMU's standard VGA (e.g. vmdisp9x's BoxV driver,
"QEMU SVGA PCI"), the setup CABs on the disk, and a PCnet card at PCI
slot 3 with TCP/IP and Client for Microsoft Networks.

**The disks** are made once:

    tools/vm/make-vm.sh

| IDE slot | Drive | Image | Notes |
| --- | --- | --- | --- |
| primary master | C: | `$DISK` | qcow2, a standalone copy of `$BASE` (not an overlay), with offline snapshots |
| primary slave | D: | `$TRANSFER` | 2 GiB raw, MBR with one FAT32 LBA partition (type 0x0c) at sector 2048, because Windows 98 does not use an unpartitioned fixed disk. On the host: `mcopy -i "$TRANSFER_MT"` |
| secondary slave (`ide1-cd1`) | CD drive | empty, or `VM_CD` | `vmctl.py hmp "change ide1-cd1 /path/x.iso"` puts an image in at run time. QEMU's `-drive` takes no commas in a file name, so the script goes through a link |

`make-vm.sh` reads `$BASE` with `qemu-img convert -U` into a raw image,
writes into that copy with mtools, converts it to `$DISK` and takes
snapshot `base`:

- `MSDOS.SYS` `[Options]`: `BootMenu=1`, `BootMenuDefault=2`,
  `BootMenuDelay=2` (every boot takes "Logged (\BOOTLOG.TXT)" after two
  seconds), `Logo=0` (the boot stays in text mode until the desktop
  starts), `AutoScan=2` (after an unclean stop ScanDisk repairs without
  asking). The file must stay larger than 1024 bytes, so its padding
  lines are kept.
- `C:\RCAGENT.KEY` from `$RCAGENT_KEY_FILE` when that exists.

It also creates `$TRANSFER` and copies RCAGENT's build to `D:\RCAGENT`.
Existing disks are left alone: delete one to make it again, or go back
to a snapshot.

**Transfer disk rules.** The host writes D: only while the VM is off. A
running Windows caches D:'s directory and does not see files added
under it, and a host write while Windows writes D: corrupts the file
system. `deploy.sh` refuses to write while the VM runs. With the VM
running, files go in and out through the agent (`remote.sh put`, `get`).

### Starting the VM

    tools/vm/run-win98.sh                 # foreground (cycle.sh starts it in the background)
    VM_DISPLAY=gtk tools/vm/run-win98.sh  # with a window

| Part | QEMU | Notes |
| --- | --- | --- |
| machine | `-machine pc,accel=kvm -smp 1 -m $MEM -cpu $VM_CPU -rtc base=localtime` | i440FX/PIIX3 |
| display | `-vga std`, `-display ${VM_DISPLAY:-none}` | screenshots through the monitor |
| USB | `-usb` (PIIX3 UHCI) | no USB tablet: the PS/2 mouse is QEMU's active mouse |
| control card | `-device pcnet,addr=03,mac=52:54:00:12:34:56`, `-netdev user,net=10.0.2.0/24,hostfwd=tcp:127.0.0.1:$AGENT_PORT-:9898` | keep the slot and MAC Windows installed it with: in another slot Windows sees a new card without TCP/IP |
| device under test | `-device e1000e,addr=04,mac=$DUT_MAC`, `-netdev user,id=dut,net=10.0.3.0/24` with the services' forwards and `${VM_DUT_NET}` | `VM_DUT_PCAP=<file>` records the network's frames (`filter-dump`). `VM_DUT=0` leaves the card out |
| LAN card (optional) | `VM_LAN_TAP`, `VM_LAN_MAC`: `-device pcnet,addr=05`, `-netdev tap,id=lan,fd=3` | a second PCnet on a macvtap, "The VM on the LAN" below |
| test only | `VM_CTL_SERVICES=1` | the services' forwards on the control network too, at 10.0.2.4 |
| logs | `-serial file:$SERIAL`, `-debugcon file:$DEBUGCON` | QEMU truncates both at start |
| monitor | `-monitor unix:$MON,server,nowait`, `-pidfile $VM_DIR/qemu.pid` | |
| debugging | `VM_GDB=<port>`: `-gdb tcp:127.0.0.1:<port>` | off by default |

The script refuses while a QEMU on `$DISK` runs (a second one would
replace the monitor socket of the first) and while `$AGENT_PORT` is
taken on the host.

### Driving it headless

`tools/vm/vmctl.py` speaks QEMU's HMP monitor on `$MON`:

    python3 tools/vm/vmctl.py shot tmp/vm/s.png       # screendump as PNG
    python3 tools/vm/vmctl.py keys ctrl-esc r          # QEMU sendkey names
    python3 tools/vm/vmctl.py type 'C:\WINDOWS\WINIPCFG.EXE\n'
    python3 tools/vm/vmctl.py click 30 588             # left click at a screen pixel
    python3 tools/vm/vmctl.py hmp info pci

- `type` takes `\n` for Enter and `\t` for Tab. Every other backslash
  is typed as written, so Windows paths need no doubling. `\\` gives one
  backslash, for a path that would otherwise contain `\n` or `\t`.
- `click` pushes the pointer into the top-left corner and moves it in
  steps of 5 mickeys, below Windows' acceleration threshold. It is exact
  at 640x480 and 800x600 on an idle host. Under host load its relative
  steps arrive merged and the click lands short. With Windows' default
  mouse acceleration (a fresh install from the CD) the pointer lands at
  about twice the asked coordinates, so use the keyboard there.
- Window positions move between runs. Take a screenshot before every
  click and click from it, not from remembered coordinates.
- **Wait for the desktop to settle before sending input.** Keys and
  clicks sent while the first boot's desktop still shows the hourglass
  can hang the shell for good (only a hard stop gets out). `cycle.sh`
  waits for Explorer and Systray to run and 15 s more.
- Ctrl+Alt+Del reaches Windows through the keyboard controller even
  when the shell does not react: the Close Program dialog shows what
  runs.
- QEMU serves one monitor client at a time, so `vmctl.py` connects per
  command and each connection is short.
- After hours without input Windows turns the display off and a
  screenshot is black. Send a key (Shift) first.
- Control panels open without the Start menu: `remote.sh run
  'C:\WINDOWS\CONTROL.EXE NETCPL.CPL'` (Network) and
  `'C:\WINDOWS\CONTROL.EXE SYSDM.CPL,,1'` (Device Manager).

### Guest set-up

The steps that turn a base image into the clean guest every driver
test starts from:

1. **Disks**: `tools/vm/make-vm.sh`. At the first boot the startup menu
   takes "Logged (\BOOTLOG.TXT)" after two seconds. The Add New
   Hardware Wizard comes up for the `e1000e` (step 4): Cancel for now,
   and wait for the desktop to settle.
2. **Network components**: Client for Microsoft Networks, TCP/IP bound
   to the PCnet with DHCP, primary logon "Windows Logon" (no logon
   dialog). On an image without them: Control Panel > Network > Add >
   Protocol > Microsoft > TCP/IP, and Add > Client > Microsoft > Client
   for Microsoft Networks, with the CABs from the disk when Windows
   asks for the CD (`C:\WINCD` on a QuickInstall image), then restart.
   Bind nothing to the `e1000e`. The PCnet gets 10.0.2.15 from QEMU,
   gateway and DHCP server 10.0.2.2, DNS 10.0.2.3 (`winipcfg /all
   /batch`).
3. **RCAGENT**: Start > Run, `D:\RCAGENT\RCAGENT.EXE /install /allow
   10.0.2.2` ("Remote control: RCAGENT" below). Then `tools/vm/remote.sh
   ping` from the host.
4. **The new card.** Cancelling the Add New Hardware Wizard leaves no
   device node, so the wizard comes back at every boot. Let it finish
   without a driver: Next, "Search for the best driver" with no location
   ticked, Next ("Windows was unable to locate a driver"), Next, Finish.
   The card is then "Other devices > PCI Ethernet Controller" in Device
   Manager. Its node
   `Enum\PCI\VEN_8086&DEV_10D3&SUBSYS_00008086&REV_00\BUS_00&DEV_04&FUNC_00`
   has `Class` "Unknown" and `ConfigFlags` 0x40, and later boots do not
   ask again. The driver's INF installs onto this node.

   On an image made with Windows 9x QuickInstall the wizard instead
   names the card "82574L Gigabit Network Connection (NDIS2)": the
   driver library in `C:\DRIVER`, on the `OtherDevicePath` search path,
   has `e1000nd2.inf`, an NDIS2-wrapper INF that matches 8086:10D3,
   8086:1502 and 8086:1503. To take it out, set
   `HKLM\Software\Microsoft\Windows\CurrentVersion` `OtherDevicePath`
   to `C:\WINDOWS\INF\OTHER` (a `.reg` file merged with `regedit /s`),
   delete `C:\WINDOWS\INF\DRVIDX.BIN` and `DRVDATA.BIN` (the driver
   database, which Windows rebuilds from the INFs on the search path)
   and reboot. The wizard then names the card "PCI Ethernet Controller".
5. **Display**: `HKLM\Config\0001\Display\Settings` `Resolution`
   "800,600" and `BitsPerPixel` "16", merged with `regedit /s`, give
   800x600 at 16 bpp after a reboot.
6. **DMA for the disk**: Device Manager > Disk drives > the first
   "GENERIC IDE DISK TYPE95" > Properties > Settings > DMA, OK to the
   "Unsupported hardware alert". At "You must restart your computer"
   answer No, then run `tools/vm/stop.sh` and boot. The box sets
   `DMACurrentlyUsed` to 01 in the disk's node under
   `HKLM\Enum\ESDI\GENERIC_IDE__DISK_TYPE95_`. Without DMA the guest
   moves every disk byte by PIO on its one CPU, and after a large write
   to `C:` its network falls to a few Mbit/s for minutes while the disk
   cache writes back ([performance.md](performance.md), "Disk").
7. **Snapshot**: `tools/vm/stop.sh`, then `qemu-img snapshot -c clean
   "$DISK"`.

### Remote control: RCAGENT

The scripts drive Windows through
[RCAGENT](https://github.com/oblakhh/RCAGENT). Its own documentation
has the installation, the verbs and the exit codes. What this
repository uses:

- The agent runs in the guest, listens on TCP 9898, accepts only the
  addresses given with `/allow` (10.0.2.2 in the VM), and needs the
  token in `C:\RCAGENT.KEY`, the same line as `$RCAGENT_KEY_FILE` on the
  host. `/install` copies it to `C:\RCAGENT\` and starts it from
  `HKLM\...\RunServices` at every boot, before the logon and before
  Explorer. It answers before the desktop is ready. `remote.sh ps`
  lists `SYSTRAY.EXE` once it is.
- `tools/vm/remote.sh VERB ARGS...` is RCAGENT's client
  (`$RCAGENT_DIR/host/rcremote.py`) aimed at `AGENT_HOST:AGENT_PORT`.
  Without `VM_AGENT_HOST` it also follows `RCAGENT_HOST` and
  `RCAGENT_PORT` (default 9898), as the client itself does. `stop.sh`
  and `cycle.sh` stay on the VM.
- The verbs the scripts need: `ping`, `put`, `get` (binary exact, also
  over the loaded driver file), `run` (detached, or with `--wait
  --timeout N` for the exit code, `--capture` for the output through
  `COMMAND.COM`, `--hidden`, `--shell` for redirection), `ls`, `rm`,
  `mkdir`, `ps`, `kill`, `shot`, `windows`, `reboot`, `poweroff`.

The token is a shared secret that never goes into a repository:

    mkdir -p $HOME/.config/rcagent
    head -c 18 /dev/urandom | base64 > $HOME/.config/rcagent/rcagent.key
    chmod 600 $HOME/.config/rcagent/rcagent.key

It is in the guest's C: (and so in its snapshots), one more reason to
keep the images private. From the host:

    tools/vm/remote.sh ping
    tools/vm/remote.sh put local.reg 'C:\X.REG'
    tools/vm/remote.sh run --wait --timeout 30 'C:\WINDOWS\REGEDIT.EXE /s C:\X.REG'
    tools/vm/remote.sh get 'C:\BOOTLOG.TXT' tmp/vm/bootlog.txt
    tools/vm/remote.sh poweroff

### Logs and looking inside the guest

| Channel | Who writes | On the host |
| --- | --- | --- |
| port 0xE9 (QEMU debugcon) | the driver (`e1k [I] ...` lines, when the port reads back 0xE9), DOS programs | `$DEBUGCON` |
| COM1 | nothing | `$SERIAL` |
| `C:\BOOTLOG.TXT` | Windows, at every boot: every VxD and driver load, `LoadFailed` lines, `Loading PNP drivers of ...` per device | `remote.sh get 'C:\BOOTLOG.TXT' ...`, or `vmget.sh BOOTLOG.TXT` with the VM off |

QEMU truncates `$SERIAL` and `$DEBUGCON` when it starts, so copy a
boot's log before the next start. Port 0xE9 reads back 0xE9 in the
guest (DEBUG.EXE: `i e9` prints `E9`), and what the guest writes there
lands in `$DEBUGCON`.

A boot log of a clean guest has `LoadFailed = ndis2sup.vxd` (normal: no
NDIS2 driver) and `INITCOMPLETEFAILED = SDVXD`. A card's lines are
`Loading PNP drivers of <description> (PCI\VEN_...)`, `Started ...`,
`Enumerated ...`.

`tools/vm/vmget.sh FILE...` copies files off C: into `$OUT` from a raw
copy of the disk. With the VM running, files written in the current
boot may still sit in Windows' cache, so use it with the VM off. The
registry: `remote.sh run --wait 'C:\WINDOWS\REGEDIT.EXE /e C:\X.REG
"HKEY_LOCAL_MACHINE\Enum\PCI"'` and `get`. The key goes in quotes:
without them the export of a key with `&` in its name writes nothing.

### Deploying a build

    make && tools/vm/deploy.sh      # with the VM off

copies `build/win98/*.sys` and `install/*.inf`, `*.bat`, `*.reg`,
`*.txt` under upper-case 8.3 names to `D:\E1K`, replacing what was
there, through `tools/vm/deploy/E1K`. It refuses INF, BAT and REG files
with a line without CR (Windows 98 needs CR LF, and COMMAND.COM runs
nothing of a batch file without), names that are not 8.3, a build
without a `.sys`, and writing while the VM runs.

### Shutting down and snapshots

    tools/vm/stop.sh

shuts Windows down through the agent's `poweroff` (or, without the
agent, Start > Shut Down by keyboard through the monitor: `ctrl-esc u`,
`alt-s ret`), and waits for QEMU to exit. It never kills QEMU. A guest
that does not go down needs a look (`vmctl.py shot`). The last resort
is `vmctl.py hmp quit`, an unclean stop after which ScanDisk runs at
the next boot.

Offline snapshots of `$DISK` are the undo button, taken and restored
only with the VM off and after a clean shutdown:

    qemu-img snapshot -l "$DISK"
    qemu-img snapshot -c NAME "$DISK"
    qemu-img snapshot -a clean "$DISK"     # back to the clean guest

`make-vm.sh` makes `base` (never booted). Take one of the clean guest
once it is set up (e.g. `clean`: the card an unknown device without a
driver), which is the reset point for every driver test, and
optionally one with the driver installed, to repeat manual steps
without the install. The transfer disk is not part of a snapshot.

### The dev loop

    make && tools/vm/cycle.sh          # or: tools/vm/cycle.sh --no-deploy

1. `stop.sh` when the VM runs.
2. `deploy.sh` (not with `--no-deploy`).
3. `run-win98.sh` in the background, QEMU's output in `$OUT/vm.out`.
4. While the screen is in text mode during the first 25 s, `2` and
   Enter in the startup menu. That is the default anyway, but it covers
   a boot after an unclean stop, where Windows offers Safe mode.
5. Waits for the agent and Explorer's Systray, then 15 s more.

From the VM off to a settled desktop takes 40 to 64 s. Installing the
driver and judging a run are [testing.md](testing.md)'s procedures.

### The test network

The `e1000e` sits on its own QEMU user network, 10.0.3.0/24, with
QEMU's defaults: gateway and DHCP server 10.0.3.2, DNS forwarder
10.0.3.3, the guest's lease 10.0.3.15. `VM_DUT_NET` appends options to
that `-netdev`. A user network carries IP only (NetBEUI frames are
dropped) and does not let the host connect to the guest.

**The host services** (`tools/vm/services.sh start|stop|status`) run as
the user, on 127.0.0.1 only, detached until `stop`, whether the VM runs
or not:

| Service | Host (127.0.0.1) | Guest side | What |
| --- | --- | --- | --- |
| SMB | 13139 | `\\E1KHOST\SUITE` at 10.0.3.4:139 | an `smbd` of our own (`$SVC_DIR/smb/smb.conf` from `tools/vm/smb.conf.in`): SMB1 (`server min protocol = NT1`), LANMAN and NTLMv1 authentication, every user the guest account, NetBIOS name service off. Share `SUITE` = `$SVC_ROOT/share` |
| FTP | 13021 | 10.0.3.4:21 | `tools/linux/ftpd.py`, root `$SVC_ROOT/ftp`, any user and password. Passive ports 13050-13053 at 10.0.3.2 |
| HTTP | 13080 | 10.0.3.4:80, 10.0.3.2:13080 | `python3 -m http.server`, root `$SVC_ROOT/www` (`index.html` titled "W98E1KE network suite", the test file) |
| nettest | 13101 TCP and UDP | 10.0.3.2:13101 | `tools/linux/nettest.py server` |

The test file `$SVC_ROOT/testdata/TESTDATA.BIN` (`--size MB` random
bytes, 100 MiB by default) and `TESTDATA.SUM` (its size, CRC-32 and
SHA-256) are linked into `share/`, `ftp/` and `www/`.
`share/SUITE20M.BIN` is its first 20 MiB for the DOS box, with
`SUITE20M.SUM`. Uploads go to `share/UP` and `ftp/UP`. `services.sh
status` probes each service from the host (`tools/linux/svcprobe.py`:
an SMB1 negotiate that must pick "NT LM 0.12", FTP in both modes, HTTP,
nettest).

**How the guest reaches them.** QEMU's user network maps connections to
its gateway address (10.0.3.2) to the host's 127.0.0.1, same port: the
nettest server, the FTP passive ports and HTTP's own port are reached
there. Windows 98 needs ports 139 and 21, and the web page is nicer on
80, so `run-win98.sh` adds three forwards from a fixed address of the
network, 10.0.3.4, to the services (`svc_fwd` in `vm.conf`):

    guestfwd=tcp:10.0.3.4:139-cmd:socat -lf $SVC_DIR/fwd.log STDIO TCP:127.0.0.1:13139   (and 21, 80)

QEMU starts one `socat` per guest connection (a `guestfwd` to a chardev
would be one connection for QEMU's lifetime). Other ports of 10.0.3.4
lead nowhere. QEMU answers a ping of 10.0.3.2 itself, 10.0.3.4 does not
answer pings.

**SMB by name.** `NET USE` with an IP address (`\\10.0.3.4\SUITE`)
fails with error 53 ("The computer name specified in the network path
cannot be located"). With `10.0.3.4 E1KHOST #PRE` in
`C:\WINDOWS\LMHOSTS` and `NBTSTAT -R`, `NET USE Z: \\E1KHOST\SUITE`
connects as the guest user without a password prompt. NetBIOS name
queries (UDP 137) do not reach the host, so LMHOSTS replaces them.

**Active-mode FTP.** Windows 98's `FTP.EXE` knows only active mode: it
sends `PORT` and waits for the server to connect to the guest, which
the user network does not allow, and libslirp rewrites no `PORT`.
`ftpd.py` therefore adds a forward for each data connection through
QEMU's monitor (`hostfwd_add dut tcp:127.0.0.1:H-10.0.3.15:P`, removed
after the transfer), so it uses the monitor socket for a moment per
transfer and a `vmctl.py` command waits until it is done. Its data
connections time out after 600 s without progress, because the guest
can stop reading for minutes while its disk cache writes back. Its
passive sockets set `SO_REUSEADDR`, so that probes in quick succession
do not end in "421 No passive port free".

**Without the driver.** With `VM_CTL_SERVICES=1` the same forwards are
on the control network at 10.0.2.4, and `services.sh` started with
`SVC_NET=ctl` aims the FTP forwards at the `ctl` netdev
([testing.md](testing.md), "Trying the tools without the driver").

### The VM on the LAN

A NetBEUI session with a real PC needs a second Windows machine on its
Ethernet segment. The VM can be that machine through a third card, a
second PCnet on a macvtap of the host's LAN interface. A macvtap gives
the guest a MAC address of its own on the LAN, without a bridge and
without root for QEMU: root makes the interface once, the user opens
its character device.

    sudo ip link add link IF name macvtap0 type macvtap mode bridge
    sudo ip link set macvtap0 up
    sudo chown $USER /dev/tap$(cat /sys/class/net/macvtap0/ifindex)
    cat /sys/class/net/macvtap0/address      # the MAC the guest card must have

`sudo ip link del macvtap0` takes it away. Then:

    VM_DUT=0 VM_LAN_TAP=/dev/tapN VM_LAN_MAC=MAC VM_LAN_PCAP=$PWD/tmp/lan.pcap tools/vm/cycle.sh --no-deploy

| Variable | What |
| --- | --- |
| `VM_LAN_TAP` | the macvtap's `/dev/tapN`. `run-win98.sh` opens it as descriptor 3 and adds `-device pcnet,netdev=lan,addr=05,mac=$VM_LAN_MAC -netdev tap,id=lan,fd=3` |
| `VM_LAN_MAC` | the macvtap's MAC: QEMU's card must send with it, or the macvtap drops the frames |
| `VM_LAN_PCAP` | every frame of that card into a pcap file (`filter-dump`): the capture when the host may not capture on its interface (`tcpdump` needs `CAP_NET_RAW`) |
| `VM_DUT=0` | the `e1000e` and its network left out |

- The host cannot reach the guest over a macvtap in bridge mode, but
  the guest reaches every other machine on the LAN. The control card
  stays on QEMU's user network with the agent forwarded as always.
- The guest sees the LAN's broadcast and multicast frames, and the
  host's own traffic over `macvtap0` if the host has an address on it
  (IPv6 autoconfigures one): noise in the capture, not the guest's.
- Windows finds the card as a new device (its own PCnet driver, no
  prompt for files) and binds every installed protocol to it. The two
  PCnets then have the same name in the Network dialog. Another
  `DriverDesc` in the LAN card's class key
  (`HKLM\System\CurrentControlSet\Services\Class\Net\000N`) tells them
  apart. Each card's Properties > Bindings sets which protocol it
  carries.
- With NetBEUI only on the LAN card the guest has no IP address on the
  LAN, and a session with it can only be NetBEUI.

### A VM installed from the CD

A second guest for the strict kit test: a Windows 98 SE installed from
its own CD with nothing added, QEMU's `e1000e` its only network card,
as a user's PC is before the kit. It has no control card and no agent,
so it is driven through the monitor only, and files reach it on a
floppy image.

    tools/vm/run-stock.sh                        # from C:
    STOCK_BOOT=d tools/vm/run-stock.sh           # from the CD (Setup)
    STOCK_FDA=kit.img tools/vm/run-stock.sh      # with a floppy image in A:
    python3 tools/vm/vmctl.py --sock $STOCK_DIR/mon.sock shot s.png

The machine is `run-win98.sh`'s without the PCnet and the transfer
disk: C: (`$STOCK_DIR/stock.qcow2`) on the primary master, the CD drive
on the secondary master (`ide1-cd0`, image `$STOCK_DIR/win98se.iso` or
`STOCK_CD`, `STOCK_CD=none` leaves it empty), the floppy drive A:, the
`e1000e` at 00:04.0 on the test network with the services' forwards.
`STOCK_DIR` defaults to `$HOME/win98-stock`. It uses the test network's
host ports, so it does not run beside the other VM.

**Setup** takes about 55 minutes under KVM:

1. `qemu-img create -f qcow2 $STOCK_DIR/stock.qcow2 4G`, then start
   with `STOCK_BOOT=d`. The CD's first menu boots the hard disk after 5
   seconds, so send `2` at once, then take "Start Windows 98 Setup from
   CD-ROM".
2. Setup: "Configure unallocated disk space", "Yes, enable large disk
   support", restart, the CD's menu again. In the wizard: Typical,
   "Install the most common components". Copying takes about 20
   minutes. Keep the product key out of the repository and out of saved
   screenshots.
3. After the restart: name, license, key, hardware detection, Date/Time
   and "Updating System Settings", which sits for about 10 minutes with
   the disk busy. Then the logon and the desktop.
4. **Add the PCI bus.** Under QEMU's SeaBIOS, Setup finds a Plug and
   Play BIOS and no ACPI BIOS it accepts (`C:\DETLOG.TXT`: `*PNP0C00`,
   `PCIBUS=` empty). That enumerator does not start (Device Manager:
   "Plug and Play BIOS", Code 24), so Windows sees no PCI device at
   all. Control Panel > Add New Hardware > "No, the device isn't in the
   list" > "No, I want to select the hardware from a list" > System
   devices > (Standard system devices) > PCI bus. Windows then finds the
   PCI functions one wizard at a time over three restarts.
5. In that round the CD drive is gone until the restart after the
   bus-master IDE controller's driver, so the USB controller's wizard
   fails (an "Unknown Device", error 1FB): remove it in Device Manager
   after the restart and Refresh. Setup's own "Standard Display Adapter
   (VGA)" conflicts with the PCI one: remove it. For the "PCI Ethernet
   Controller" let the wizard finish without a driver.
6. Shut down and take a snapshot.

**What Typical Setup leaves.** Control Panel > Network lists Microsoft
Family Logon, Dial-Up Adapter and TCP/IP (Dial-Up Networking), no
Client for Microsoft Networks. NDIS.VXD therefore loads at every start
before any network card has a driver. Removing the Dial-Up Adapter and
Microsoft Family Logon gives a Windows with no network component, a
second useful snapshot. The install is Windows 98 4.10.2222 A with
Internet Explorer 5, 640x480 at 16 colours on "Standard PCI Graphics
Adapter (VGA)", the disk in PIO mode.

**NDIS.VXD on a fast CPU.** Microsoft's article 312108 describes a
"Windows protection error" while NDIS initializes on processors faster
than about 2.1 GHz, fixed by an updated NDIS.VXD. The unpatched
NDIS.VXD 4.10.2222 does not show it under KVM on a 3.2 GHz host. Real
unpatched hardware is untested ([ROADMAP.md](../ROADMAP.md)).

**Driving it.** The keyboard does the work (Alt+letter, Tab, arrows,
Ctrl+Tab for property tabs). The Welcome window opens at every start
(Alt+C). Internet Explorer's first start runs the Internet Connection
Wizard: "set up my Internet connection manually", "local area
network", no mail account. The Shut Down dialog remembers the last
choice. Files come back with the VM off: `qemu-img convert -O raw` of
the disk and mtools at byte offset 32256.

## A real PC

A bare-metal PC whose 82579 (the PCH's LAN function, PCI 00:19.0,
8086:1502 or 8086:1503) is the device under test. Its set-up is a
procedure for the person at its keyboard.

What it needs:

- A second network card that Windows 98 SE drives with its own driver,
  in a PCI slot (a Realtek RTL8139, a 3Com 3C905). It is the control
  path: the agent runs over it, so a driver under test that breaks the
  82579 does not cut the PC off. Without one the agent runs over the
  82579 itself, and every step that takes the link away needs the armed
  revert of [testing.md](testing.md), "A revert without the network".
- A USB stick with a Linux live system that boots in legacy (BIOS) mode
  and has `python3`, `lspci`, `ethtool` and `dmidecode`, with a copy of
  `tools/linux/hwdump.sh` and `hwdump.py`.
- A switch with the host on it. For link tests a switch port or partner
  that can run at 10 and 100 Mbit/s (and offers half duplex, if half
  duplex is to be tested). For a NetBEUI session a second Windows
  machine.
- Windows 98 SE install media, and the patches a PC of this generation
  needs (rloew's, for memory above 512 MB and large disks).
- A camera: BIOS pages and error screens are recorded as photos.

### BIOS settings

The names are those of AMI Aptio on Intel 7 Series boards.

1. Onboard LAN: **Enabled**.
2. LAN option ROM, PXE, UEFI network stack: **Disabled**. A boot ROM
   that has run leaves the controller in a state of its own, and the
   driver must be tested from the BIOS's state.
3. Intel ME and AMT: write down the ME firmware version and the state
   the BIOS shows. The tested configuration has the ME disabled.
4. Boot: **CSM** enabled, legacy boot, **Secure Boot off**. Windows 98
   needs legacy boot. The Linux live system needs Secure Boot off for
   the register dump (its kernel lockdown refuses `/dev/mem` otherwise).
5. SATA mode: **IDE** (Windows 98 has no AHCI driver).
6. USB: legacy USB support **Enabled**, xHCI mode **Disabled** where
   offered, so the ports run on the EHCI controllers.
7. A "Plug and Play OS" option, if one exists: **No**, so that the BIOS
   assigns every PCI IRQ. Leave ACPI, HPET and CPU power options as
   they are.

### Windows 98 SE

1. Before Windows touches the 82579, take the reference dump under
   Linux ([testing.md](testing.md), "The reference dump"), then switch
   the PC off at the power supply for 10 s.
2. Install Windows 98 SE **without ACPI** (`SETUP /P I`). That is the
   tested configuration: Windows then takes the PCI IRQs from the
   BIOS's `$PIR` table, which the reference dump decodes. With ACPI,
   Device Manager > System devices lists "ACPI ..." entries.
3. The control card: Windows' own driver, TCP/IP and Client for
   Microsoft Networks bound to it, with a static address in an IP
   subnet of its own (a second address on the host's interface), so
   that Windows 98 never routes the control traffic through the card
   under test.
4. The 82579 stays without a driver: "Other devices > PCI Ethernet
   Controller". If the wizard offers a driver for it, cancel. On a
   QuickInstall image take the NDIS2 wrapper off the search path as in
   "Guest set-up" step 4. A wrapper that was installed leaves real-mode
   networking behind ([testing.md](testing.md), "NetBEUI beside
   TCP/IP").
5. Disk DMA. A SATA controller in IDE mode (8086:1E00 and 1E08 on a 7
   Series board) needs a bus-master driver for Windows 98 before the
   disk's DMA box works. Without DMA an `FTP.EXE` download to disk runs
   at about 3 MB/s instead of 23, and disk writes stall the network
   ([performance.md](performance.md), "Disk"). `scanreg /restore` undoes
   a driver that does not boot.
6. RCAGENT: copy its kit to the PC and the token to `C:\RCAGENT.KEY`,
   then `RCAGENT.EXE /install /allow HOSTIP` with the host's address.
7. The boot menu: `C:\MSDOS.SYS` of a normal install shows no menu.
   Press F8 at start (after the BIOS, before the logo) for the Startup
   Menu: "Logged (\BOOTLOG.TXT)" writes the boot log for that start,
   "Safe mode" loads no network driver, "Command prompt only" is the
   way to the driver's breadcrumbs after a hang.

Resources are stable from boot to boot: Windows keeps the BIOS's
assignment (an IRQ, BAR0 of 128 KiB, BAR1 of 4 KiB, 32 bytes of I/O).
Only a disable and enable reassigns them until the next boot
([windows98-ndis.md](windows98-ndis.md), "Resources").

### Control from the host

`remote.sh` aimed at the PC is the same client as for the VM:

    export RCAGENT_HOST=192.168.1.20 RCAGENT_KEY_FILE=$HOME/.config/rcagent/pc.key
    tools/vm/remote.sh ping
    tools/vm/remote.sh put build/tools/E1KLOG.EXE 'C:\E1K\E1KLOG.EXE'
    tools/vm/remote.sh run --wait --timeout 30 'C:\E1K\E1KLOG.EXE /o C:\E1K\E1K.LOG'
    tools/vm/remote.sh get 'C:\E1K\E1K.LOG' tmp/pc/e1k.log
    tools/vm/remote.sh shot tmp/pc/screen.png

(`VM_AGENT_HOST` and `VM_AGENT_PORT=9898` do the same for every
script.) A PC has no port 0xE9: the driver's log leaves it through
`E1KLOG.EXE`, which writes the log ring to a file. Nothing is captured
when the PC hangs hard, except by `E1KPM.EXE` after the reset button
([testing.md](testing.md), "After a hang"). A warm restart through the
agent answers pings again after about 19 s and the agent after 23 to
24 s. A cold boot answers 28 to 40 s after power-on.

### What to record

- The BIOS version and date, the pages changed, the CPU, the memory.
- The hwdump tarball.
- How Windows 98 SE was installed (ACPI or not, the patches, the
  display driver), the control card and its addresses.
- The IRQ list (Device Manager > Computer > Properties > "Interrupt
  request (IRQ)") and the 82579's Resources tab.
- The `pch2 at start` line of the driver's first start (`FWSM` tells
  the ME's state).

Keep such a record outside the repository: it names your machine.
