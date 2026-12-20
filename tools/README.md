# tools: build helpers, checkers, the VM and the test programs

Everything in the repository that is not the driver: the scripts that
build and package it, the checkers `make test` runs, the scripts that
run the Windows 98 SE VM, the network test programs with their host
counterparts, the driver's log dump tool, the diagnostics for a real
PC, and the reference dump of an 82579 under Linux. The build is
described in [docs/build.md](../docs/build.md), the set-up in
[docs/development.md](../docs/development.md), the test procedures in
[docs/testing.md](../docs/testing.md). Remote control of Windows 98
goes through [RCAGENT](https://github.com/oblakhh/RCAGENT)
(`vm/remote.sh` is its client aimed at the VM or a PC).

Contents:

- The index
- The test programs
- E1KLOG.EXE
- DEVCYCL.EXE
- E1KWD.EXE
- PCISCAN.EXE, DPMIMAP.EXE, PEEK.EXE
- E1KPM.EXE
- hwdump.sh

## The index

| Path | What | Docs |
| --- | --- | --- |
| `build_all.sh` | make, make test, make kit, natively and in the build container | docs/build.md |
| `docker-build.sh` | the build in the container of `docker/Dockerfile` | docker/README.md |
| `package_release.sh`, `source_archive.sh`, `release_notes.sh` | the release's kit and source archive into `dist/`, and its notes from `RELEASE-NOTES.md` | docs/build.md |
| `gen/check_imports.py` | the driver's import and image audit against `gen/exports/win98se/ndis.txt` (`make audit`) | docs/toolchain.md |
| `gen/check_win32.py` | the test programs' audit: imports by name from allowed DLLs, each in `gen/exports/win98se/<dll>.txt`, console or GUI subsystem 4.0, no TLS. `exports DLL` makes such a list from a Windows 98 DLL | below |
| `gen/exports/win98se/` | export lists of a Windows 98 SE installation: `ndis.txt` (docs/windows98-ndis.md, "Exports"), `kernel32.txt`, `wsock32.txt`, `advapi32.txt`, `cfgmgr32.txt`, `user32.txt` | |
| `gen/check_version.py`, `gen/pe_checksum.py`, `gen/fetch-refs.sh` | the version check, the PE checksum, the pinned reference clones | docs/build.md |
| `vm/` | the VM's scripts: disks, start, monitor, agent, deploy, the dev loop, the test network's services, the network suite | [vm/README.md](vm/README.md) |
| `win98/nettest/nettest.c` | `NETTEST.EXE`: TCP throughput both ways, UDP round trip, an HTTP GET with CRC-32, a file's CRC-32 | below |
| `win98/e1klog/e1klog.c` | `E1KLOG.EXE`: the driver's log ring to a file or standard output, once or following, with the breadcrumbs | below |
| `win98/devcycle/devcycle.c` | `DEVCYCL.EXE`: a device disabled and enabled again through `CFGMGR32.DLL` | below |
| `win98/e1kwd/e1kwd.c` | `E1KWD.EXE`: a revert without the network, started once from `RunServicesOnce` | below |
| `win98/pciscan/pciscan.c`, `peek.c`, `dpmimap.c` | `PCISCAN.EXE`, `PEEK.EXE`, `DPMIMAP.EXE`: read-only diagnostics for a device that answers where no BAR says so | below |
| `dos/e1kpm/e1kpm.c`, `pmscan.h` | `E1KPM.EXE`: the post-mortem after a hang, a 16-bit DOS program | below |
| `dos/e1kpm/test_pmscan.c` | its search on the host, against a ring written as the driver writes it (`make test`) | |
| `common/crumbdec.h` | the breadcrumbs as text, for `E1KLOG.EXE` and `E1KPM.EXE` | ndis/design.md section 13 |
| `linux/hwdump.sh`, `hwdump.py` | the reference dump of an 82579 under a Linux live system | below |
| `linux/nettest.py` | NETTEST's host counterpart: the TCP and UDP server (run by `vm/services.sh`) and the same client modes | below |
| `linux/ftpd.py` | the test network's FTP server (active mode to the control connection's peer or through a QEMU forward, passive on fixed ports). Any user and password, so never for a real network | docs/development.md, "The test network" |
| `linux/svcprobe.py` | `smb\|ftp\|http\|nettest PORT [ADDR]`: checks from the host that a service answers (SMB1 negotiate, FTP both modes, HTTP, nettest) | |
| `linux/selftest.sh` | the host programs against each other on 127.0.0.1, ports 23000 + n, no VM (`make tools-test`) | |

## The test programs

    make tools          # build/tools/NETTEST.EXE, E1KLOG.EXE, DEVCYCL.EXE, E1KWD.EXE, PCISCAN.EXE
                        # and PEEK.EXE with their import audit, plus E1KPM.EXE and DPMIMAP.EXE
                        # when Open Watcom is in $WATCOM (/opt/watcom)
    make e1kpm          # build/tools/E1KPM.EXE alone
    make dpmimap        # build/tools/DPMIMAP.EXE alone
    make tools-test     # also tools/linux/selftest.sh
    make test           # includes tools-audit, hwdump-test and pmscan-test (mk/tools.mk)

The Win32 programs are built with MinGW-w64 without a C runtime
(`-nostartfiles -nodefaultlibs`, entry `start`), x87 only (`-march=i686
-mno-sse`), subsystem version 4.0. `check_win32.py` checks every import
against the export lists of Windows 98 SE:

| Program | Subsystem | Imports from |
| --- | --- | --- |
| `NETTEST.EXE` | console | `KERNEL32.DLL`, `WSOCK32.DLL` (Winsock 1.1) |
| `E1KLOG.EXE` | console | `KERNEL32.DLL`, `ADVAPI32.DLL` |
| `DEVCYCL.EXE` | GUI, no window | `KERNEL32.DLL`, `CFGMGR32.DLL` |
| `E1KWD.EXE` | GUI, no window | `KERNEL32.DLL`, `USER32.DLL` |
| `PCISCAN.EXE` | console | `KERNEL32.DLL`, `ADVAPI32.DLL` |
| `PEEK.EXE` | console | `KERNEL32.DLL` |

`DPMIMAP.EXE` is a Win16 program and `E1KPM.EXE` a 16-bit DOS program
(Open Watcom), which `check_win32.py` does not read.

    NETTEST [-h IP] [-p PORT] [-b LOCALIP] [-n N] [-s SIZE] [-w BUF] [-t MS]
            [-i MS] [-o OUT] [-f FILE] up | down | rtt | get PATH | sum FILE | version

| Mode | What | Defaults |
| --- | --- | --- |
| `up`, `down` | TCP to or from `nettest.py server`: N bytes of a fixed pattern, checked byte for byte by the receiver | 10.0.3.4:13101, N = 100 MiB |
| `rtt` | N UDP probes of SIZE bytes, one at a time (or every `-i` ms), each waiting up to `-t` ms for its echo. Reports lost probes and the min, median, p99 and max round trip in µs (QueryPerformanceCounter) | N = 1000, SIZE = 64, `-t` 1000 |
| `get PATH` | HTTP/1.0 GET: status, bytes, CRC-32 of the body. `-f` saves it | port 80 |
| `sum FILE` | bytes and CRC-32 of a file (zlib's CRC-32) | |

`-b` binds to a local address first, so that the traffic leaves through
that card. `-w` sets the socket buffers. `-o` appends the result lines
to a file as well. The output is one line `nettest mode=... key=value
... result=ok|fail`, then `done rc=N`. The exit code is N (0 ok, 1 the
test failed, 2 usage, 3 a network or file error).

On the host, `tools/linux/nettest.py server [--bind] [--port] [--log]`
serves TCP and UDP on one port, and `nettest.py up|down|rtt` speak the
same protocol for loopback tests. Its docstring has the protocol (a
line `NT1 up N` or `NT1 down N`, then the pattern, a 64 KiB block of
xorshift32 words).

## E1KLOG.EXE

    E1KLOG [/o FILE] [/a] [/c] [/follow [SECS]] [/addr HEX]

Writes the log ring of `W98E1KE.SYS` (ndis/design.md section 13) to
standard output, or to FILE with `/o` (created, or appended to with
`/a`), with CR LF line ends. With a wrapped ring it writes the last 64
KiB from a line boundary.

- It finds the ring through the `LogRing` value the driver writes into
  its driver key. `/addr` gives the address by hand (the driver logs
  it).
- `/c` adds the driver's breadcrumbs (ndis/design.md section 13,
  "Breadcrumbs"), decoded into lines that start with `crumbs: `: where
  each context is, the stack, the counters, the ring positions, the
  lost-DPC timer, NDIS's state at the latest lost
  `MiniportHandleInterrupt`, the last `ICR` values and handler entries,
  with times relative to the newest time stamp in the block. The block
  lies after the ring and names its own address.
- `E1KLOG.EXE` and `E1KPM.EXE` decode only the block layout they were
  built with. Use the tools built with the installed driver.
- Without a loaded driver there is no ring: `LogRing` still holds the
  address of an earlier start, and the tool says that it holds no log
  ring. The adapter's problem code (Device Manager, or `Problem` in
  `HKEY_DYN_DATA\Config Manager\Enum`) says why Windows did not start
  it.
- `/follow` keeps adding the lines the driver logs, every 250 ms, for
  SECS seconds or until killed. It reports lines lost when the driver
  logs more than 64 KiB between two looks, and waits for the ring to
  come back when the driver goes away.
- Status lines start with `e1klog:` and go to standard output. Exit
  code: 0 ok, 1 no ring found or it went away, 2 usage, 3 the file
  could not be opened.

Through the agent (`run --capture` sees standard output only and
returns `COMMAND.COM`'s exit code, while a plain `run --wait` returns
the tool's):

    tools/vm/remote.sh put build/tools/E1KLOG.EXE 'C:\E1KLOG.EXE'
    tools/vm/remote.sh run --wait --timeout 30 'C:\E1KLOG.EXE /o C:\E1K.LOG'
    tools/vm/remote.sh get 'C:\E1K.LOG' tmp/vm/e1k.log
    tools/vm/remote.sh run 'C:\E1KLOG.EXE /follow 600 /o C:\E1KF.LOG'   # runs on by itself

## DEVCYCL.EXE

    DEVCYCL [-l LOGFILE] [-f FLAGS] DEVICEID [SECONDS]

Disables a device and enables it again, as Device Manager's "Disable in
this hardware profile" box and its clearing do, so that the test runs
without hands at the PC (docs/testing.md, "Disable and enable, a forced
reset"). It calls `CM_Locate_DevNodeA` with the device instance ID (the
key under `HKLM\Enum`, e.g.
`PCI\VEN_8086&DEV_1502&SUBSYS_...&REV_04\BUS_00&DEV_19&FUNC_00`),
`CM_Disable_DevNode` (flags `-f`, default 0, `CM_DISABLE_POLITE`),
waits SECONDS (default 10), calls `CM_Enable_DevNode`, then
`CM_Get_DevNode_Status` once a second for up to 30 s until
`DN_STARTED`. Every step is a line in LOGFILE (default
`C:\DEVCYCL.LOG`) with the time in ms, the `CR_` code (0 is
`CR_SUCCESS`) and the status and problem number (22 is "disabled").
Exit code 0 when the device runs again, 1 when a call failed or it did
not start, 2 on a usage error.

Where the device is the agent's only network card, start it without
waiting (`remote.sh run --hidden ...`): the network is gone while it
runs and the agent answers again once the device is back. In the VM
(the agent on the PCnet) `run --wait` is fine:

    tools/vm/remote.sh put build/tools/DEVCYCL.EXE 'C:\DEVCYCL.EXE'
    tools/vm/remote.sh run --wait --timeout 120 'C:\DEVCYCL.EXE PCI\VEN_8086&DEV_10D3&SUBSYS_00008086&REV_00\BUS_00&DEV_04&FUNC_00 10'
    tools/vm/remote.sh get 'C:\DEVCYCL.LOG' tmp/vm/devcycl.log

The driver's log then has `shutdown: controller stopped`,
`MiniportHalt` with the statistics line, and a new
`MiniportInitialize`.

## E1KWD.EXE

    E1KWD SECONDS REGFILE

The revert without the network, for a setting that may leave a PC's
only network card dead (docs/testing.md, "A revert without the
network"). The same `.REG` file that makes the setting adds
`"E1KWD"="C:\\E1K\\E1KWD.EXE 300 C:\\E1K\\SPDAUTO.REG"` under
`HKLM\Software\Microsoft\Windows\CurrentVersion\RunServicesOnce`.
Windows starts it once at the next start, before the logon, and
deletes the value.

1. It starts a detached copy of itself and returns at once (an entry
   there that does not return holds up the start).
2. The copy deletes `C:\E1K\OK.FLG` and waits SECONDS for it to appear
   again (put there through the agent once the PC answers).
3. If it does not: `C:\E1K\E1KLOG.EXE /c /o C:\E1K\WDE1K.LOG` (the
   driver's log of the failed start), `REGEDIT /s REGFILE`, and a
   restart (`ExitWindowsEx`, forced 120 s later if needed).

Every step is a line in `C:\E1K\E1KWD.LOG` (the line after the restart
request is not written when Windows ends the program first). The paths
are fixed: the program, `E1KLOG.EXE` and the flag in `C:\E1K`. Exit
code: 0 done or the copy started, 2 bad arguments, 3 the copy did not
start.

## PCISCAN.EXE, DPMIMAP.EXE, PEEK.EXE

    PCISCAN [/o FILE]
    DPMIMAP [/o FILE] PHYS[,SIZE]...
    PEEK [/o FILE] ADDR[,COUNT]...

Read-only diagnostics for a chipset device hidden by the BIOS that
answers at a physical address no PCI function claims, where Windows 98
may then put a BAR (docs/windows98-ndis.md, "Resources"). They let the
owner of a board look at it:

1. `PCISCAN /o C:\PCISCAN.TXT`: every PCI function's configuration
   space (`cfg` lines: 256 bytes of Intel's functions on bus 0, the
   64-byte header of the others), each BAR's base (`bar` lines, without
   sizes since sizing a BAR writes it), and every devnode's allocation
   from `HKEY_DYN_DATA\Config Manager\Enum` (`dyn` lines). The ranges
   claimed are the BARs, the bridges' windows and the chipset's own
   (`PCIEXBAR`, `MCHBAR`, `DMIBAR`, `EPBAR`, `RCBA`). A candidate is a
   gap between them below the top of the PCI hole, such as F0000000 on
   a Q77 board.
2. `DPMIMAP /o C:\DPMIMAP.TXT F0000000,1000`: the linear address VMM
   maps that physical range at (DPMI function 0800h, from a Win16
   program, since DPMI serves 16-bit protected-mode programs). It has
   no standard output, so the line goes to the file: `phys f0000000
   size 00001000 -> linear 90039000`.
3. `PEEK 90039000,16`: 16 dwords read at that linear address. All
   `ffffffff` is nobody (QEMU's empty space reads 0). Anything else at
   an address no BAR claims is a hidden device: reserve its range (the
   kit's README.TXT). Look while the network adapter is at its start-up
   address, not on top of the range.

What they write: nothing to any device. `PCISCAN` writes the
configuration address port CF8h (configuration mechanism #1) and puts
back its previous value after each read. The data port CFCh is only
read, every register twice until two reads agree, since Windows' own
configuration accesses can come between. `DPMIMAP` adds a mapping to
VMM's page tables for the rest of the session. `PEEK` only reads, but a
read of a device register can have an effect (the controller's `ICR` at
00C0h and its statistics counters at 4000h-40FFh clear when read), so
peek only where no driver runs or at registers known to be plain. Exit
codes: 0 ok, 2 usage, 3 the file could not be opened (`DPMIMAP`: 1 the
file, 2 usage).

## E1KPM.EXE

    E1KPM [/o FILE] [/max MB]

The post-mortem after a hang (docs/testing.md, "After a hang"). A
16-bit real-mode DOS program (Open Watcom, `wcl -bt=dos -ml -3`), run
from Windows 98's "Command prompt only" after the reset button: the
reset leaves RAM as the hung Windows left it, and the program reads it
back.

1. The RAM above 1 MiB and below 4 GiB from `INT 15h` `E820h` (or
   `E801h`), unless `/max MB` caps it.
2. Every 32 KiB of it is copied into conventional memory with `INT 15h`
   `AH=87h` (the BIOS's block move, which works beside `HIMEM.SYS`),
   and every 16-byte position tested for a breadcrumb block: the
   signature, layout, size, the block's linear address against its
   offset in the page, the header's checksum, the pieces' geometry
   (`pmscan.h`). Of several valid blocks (earlier boots leave theirs in
   RAM) the newest wins: the highest boot number (`PmBoot`), then the
   longest log.
3. The ring's text pieces: first in the pages just before the block,
   as if the image were physically contiguous. Any piece not there is
   looked for by a second pass over all of RAM, as a page matching the
   piece's first four bytes and both of its sums.
4. The report, `C:\E1KPM.TXT` (or FILE), CR LF: `e1kpm:` lines (the
   memory map, the blocks found, where each piece was), the log ring
   from a line boundary (`[...]` where a piece was not found), the
   block decoded as `E1KLOG /c` does, and the PCI functions with an
   interrupt pin and their interrupt line as the BIOS set them, with
   the PCH's PIRQ routing registers and the ELCR (which devices may
   share the driver's IRQ).

It writes nothing but the report (and the PCI configuration address
port). Exit code: 0 a block found, 1 none (no driver since power-on, or
the BIOS cleared the RAM), 2 usage, 3 the report not written. It prints
one dot per 64 MiB. `test_pmscan.c` runs the search on the host.

## hwdump.sh

    sudo sh tools/linux/hwdump.sh [--dev 0000:00:19.0] [--iface IF] [--out DIR] [--no-load] [--dry-run]

Run as root on a Linux live system on the PC with the 82579, best
booted with the kernel parameters `modprobe.blacklist=e1000e
iomem=relaxed`. It writes `hwdump-<host>-<date>/` and a `.tar.gz` of
it. What to check in it: docs/testing.md, "The reference dump".

| File | What | Notes |
| --- | --- | --- |
| `system.txt` | date, kernel, its command line, the distribution, the kernel lockdown state | |
| `dmi.txt` | board, BIOS vendor, version and date, then the whole `dmidecode` | |
| `pci.txt`, `pci-dev.txt`, `pci-xxx.txt`, `pci-lpc.txt` | `lspci -tvnn` and `-nnvvv` of every device, the 82579's `-nnvvv`, `-xxxx` and sysfs attributes, `-xxx` of every device, and the LPC bridge 00:1f.0 | |
| `interrupts.txt` | `/proc/interrupts`, `/proc/iomem`, `/proc/ioports` | |
| `irq-routing.txt` | the BIOS's `$PIR` table from `/dev/mem` 0xF0000-0xFFFFF, every entry with its four pins (link value, PIRQ name, IRQ bitmap), device 0x19 marked or reported missing. Also the PCH's `PIRQA-H_ROUT` registers (00:1f.0 0x60-0x63, 0x68-0x6B), and which ACPI tables contain `_PRT` and the address 0x0019FFFF | Windows 98 without ACPI routes by `$PIR`, Linux by `_PRT` |
| `acpi/` | `/sys/firmware/acpi/tables`, copied | |
| `mmio-bios.txt` | BAR0's safe registers and BAR1's flash registers as the BIOS left them, when no driver is bound to the 82579 | |
| `linux.txt`, `dmesg.txt` | e1000e loaded and the link up (unless `--no-load`), with its `dmesg` lines, `modinfo`, its module parameters, `ip -d link` | |
| `ethtool.txt`, `ethtool-d.bin`, `ethtool-e.bin` | `ethtool`, `-i`, `-a`, `-k`, `-c`, `-g`, `-S`, `--show-eee`, `-d`, `-e`, with `-d` and `-e` raw too | e1000e's own reads, under its own locks |
| `mii.txt` | PHY registers 0-6, 9, 10, 15 through `SIOCGMIIREG` | e1000e answers from its own reads |
| `mmio-linux.txt` | the registers again with e1000e running | needs `iomem=relaxed`: e1000e holds BAR0 exclusively |

**What it never does**: write to the hardware. Files are opened
read-only, and the BARs (sysfs `resource0`, `resource1`) are mapped
with `PROT_READ`. Each register is one read of its width. The BAR0 list
leaves out what a read changes or what would race the driver: `ICR`
(read clears), `ICS` and `IMC` (write only), the statistics counters
0x4000-0x40FF (read clears), `MDIC` and `KMRNCTRLSTA` (indirect PHY and
Kumeran access). Loading e1000e and bringing the link up is Linux's
driver running the chip, which is the reference state wanted.
`--no-load` leaves it out.

**What it does not capture**: PHY registers beyond the IEEE ones (pages
768 and up, EMI, Kumeran), which need `MDIC` under the software flag
that only a driver may take. The ME's state beyond `FWSM`. The PCH's
interrupt pin and route registers in its chipset configuration space
(RCBA).

**For another family member**: registers are read only on 8086:1502
and 8086:1503. A new device ID is added to the list in `hwdump.py`
(docs/adding-a-nic.md).

`hwdump.py selftest` (in `make test`) checks the `$PIR`, PIRQ and ACPI
decoders and the register reads against synthetic data. On a host
without an 82579, `hwdump.sh --dev BDF --no-load` as a normal user runs
every step, records each failure in its file, and reads no registers of
the other device.
