# tools/vm: the Windows 98 SE test VM

Shell and Python scripts that run on the Linux host: they make the VM's
disks from a Windows 98 SE installation you made, start and drive the
VM headless, put builds onto its transfer disk, shut it down cleanly,
run the dev loop and the network suite. Every script sources `vm.conf`
for paths, ports and defaults. Set `VM_DIR` and the other `VM_`
variables in the environment for your machine. How a VM is set up is in
[docs/development.md](../../docs/development.md), the test procedures
in [docs/testing.md](../../docs/testing.md). Windows is driven through
[RCAGENT](https://github.com/oblakhh/RCAGENT), an open-source
remote-control agent for Windows 98 (`RCAGENT_DIR`, `RCAGENT_KEY_FILE`).

"Needs" says what a script needs beyond the host: the VM (a running
guest), the agent (RCAGENT answering in the guest), the VM off.

| File | What | Needs |
| --- | --- | --- |
| `vm.conf` | paths, ports and defaults every script sources | |
| `make-vm.sh` | makes C: (`$DISK`, a qcow2 copy of `$BASE` with the boot menu set in MSDOS.SYS, `C:\RCAGENT.KEY`, snapshot `base`) and D: (`$TRANSFER`, 2 GiB, MBR + FAT32 at 1 MiB), copies RCAGENT's build to `D:\RCAGENT`. It leaves existing disks alone and never writes `$BASE` | VM off |
| `run-win98.sh` | starts the VM in the foreground: KVM, one vCPU, std VGA, a PCnet (control, the agent forwarded to `127.0.0.1:$AGENT_PORT`) and an `e1000e` (device under test) on two user networks, the test services' forwards, COM1 and port 0xE9 to files, the monitor socket. Options: `VM_DISPLAY`, `VM_CD`, `VM_GDB`, `VM_DUT_NET`, `VM_DUT_PCAP`, `VM_CTL_SERVICES`, `VM_DUT=0`, `VM_LAN_TAP` with `VM_LAN_MAC` and `VM_LAN_PCAP` (a second PCnet on a macvtap). It refuses while the VM runs | |
| `run-stock.sh` | starts a VM whose Windows 98 SE was installed from its CD (`STOCK_DIR`): the `e1000e` its only card, the CD image in the drive (`STOCK_CD`), a floppy image in A: (`STOCK_FDA`), `STOCK_BOOT=d` boots the CD for Setup. No agent: driven with `vmctl.py --sock $STOCK_DIR/mon.sock` | |
| `vmctl.py` | QEMU's HMP monitor: `shot`, `keys`, `type`, `click`, `hmp`, `wait-quit` | VM |
| `remote.sh VERB ...` | RCAGENT's client (`$RCAGENT_DIR/host/rcremote.py`) aimed at this VM: `ping`, `run`, `put`, `get`, `ls`, `rm`, `ps`, `shot`, `reboot`, ... `VM_AGENT_HOST` and `VM_AGENT_PORT=9898`, or `RCAGENT_HOST`, aim it at a real PC | agent |
| `deploy.sh` | `build/win98/*.sys` and `install/*.inf`, `*.bat`, `*.reg`, `*.txt` to `D:\E1K` (staged in `deploy/E1K`, gitignored). It refuses INF, BAT and REG files without CR LF, names that are not 8.3, and a build without a `.sys` | VM off |
| `stop.sh [SECS]` | shuts Windows down cleanly (the agent's `poweroff`, else Start > Shut Down by keyboard) and waits for QEMU to exit. It never kills QEMU | |
| `cycle.sh [--no-deploy]` | the dev loop: `stop.sh`, `deploy.sh`, start, the startup menu's "Logged" entry, waits for the agent and the desktop | |
| `vmget.sh FILE...` | copies files off C: into `$OUT` from a raw copy of the disk | VM off (else stale) |
| `services.sh start\|stop\|status\|fwd` | the test network's host services on 127.0.0.1 (SMB through an smbd of our own, FTP, HTTP, the nettest server) and their test file. With `SVC_NET=lan VM_SVC_BIND=ADDR` they listen on that host address instead, for a real PC on a LAN, with their files and state in `$OUT/svc-ADDR` | |
| `smb.conf.in` | the template of the services' `smb.conf` (SMB1, LANMAN and NTLMv1, guest share `SUITE`) | |
| `netsuite.sh` | the network suite: DHCP, ping, HTTP, FTP, SMB, nettest, a soak (`--soak MIN`). Results go to `$OUT/suite/`. `--net lan` with `--config FILE` or the address options runs the same steps against a real PC on a LAN | agent, services |

Logs and screenshots of the scripts go to `$OUT` (`tmp/vm` in the
repository, gitignored), the VM's own files (disks, `serial.log`,
`debugcon.log`, `mon.sock`, `qemu.pid`) to `$VM_DIR`.

The usual session:

    tools/vm/cycle.sh                       # build on D:\E1K, VM up at the desktop
    tools/vm/remote.sh ping
    python3 tools/vm/vmctl.py shot tmp/vm/screen.png
    tools/vm/remote.sh get 'C:\BOOTLOG.TXT' tmp/vm/bootlog.txt
    cat "$VM_DIR/debugcon.log"              # the driver's log lines
    tools/vm/netsuite.sh --steps dhcp,ping,http --ping-count 100
    tools/vm/stop.sh
    qemu-img snapshot -a clean "$DISK"      # back to the clean guest (VM off)
