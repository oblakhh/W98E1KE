# Performance

What sets latency and throughput with this driver on Windows 98 SE,
the numbers measured, and where tuning could go. The mechanisms are
described in [design.md](design.md) ("Latency and interrupts", "The
data path"). The numbers are from an 82579LM on an Intel Q77 board
with the ME disabled, on a gigabit switch with a Linux host, measured
with `NETTEST` and the network suite ([testing.md](testing.md)), 100
MiB per transfer. Numbers from the VM are marked as such.

## Interrupt moderation

The receive delay timers (`RDTR`, `RADV`) are off. The interrupt
throttle `ITR` caps the interrupt rate. It is the Advanced property
"Interrupt moderation" (`InterruptModeration`):

| Setting | `ITR` | Host ping, min / median / p99 (ms) | `NETTEST rtt`, min / median / p99 (µs) | Up (Mbit/s) | Down (Mbit/s) |
| --- | --- | --- | --- | --- | --- |
| 0 off | 0 | 0.073 / 0.120 / 0.184 | 112 / 399 / 481 | 379 | 186 |
| 1 low latency, 50,000/s (default) | 78 | 0.072 / 0.123 / 0.184 | 118 / 397 / 475 | 377 | 193 |
| 2 balanced, 20,000/s | 195 | 0.104 / 0.166 / 0.230 | 144 / 400 / 481 | 365 | 190 |
| 3 high throughput, 8,000/s | 488 | 0.181 / 0.270 / 0.319 | 144 / 404 / 483 | 320 | 171 |

(1,000 pings from the host at 10 ms intervals, 1,000 UDP probes from
the PC, default socket buffers.)

- A ping from the host follows `ITR`. Low latency gives the round trip
  of "off" with the interrupt rate still bounded under load, which is
  why it is the default.
- `NETTEST rtt`'s median stays near 400 µs whatever the setting: most
  of a probe's round trip is Windows 98's path from Winsock to the
  program and back, not the card.
- Throughput with default buffers is bound by the TCP window (below),
  not by the interrupt rate. Balanced and high throughput cost round
  trip and gain nothing measurable.
- The p99 of the host's ping varies from day to day on the same
  setting (0.18 to 0.36 ms), so small differences mean little.
- Under load the driver keeps up at every setting: in a 10 h soak at
  balanced and in 890 Mbit/s downloads at low latency every interrupt
  was claimed and the receive overrun counter (`RXO`) stayed 0.
- In QEMU the model's `ITR` floor of 128 µs shows in the VM's round
  trips ([hw/82574.md](hw/82574.md) section 7).

## TCP window

Windows 98 SE's TCP/IP advertises a receive window of 8760 bytes (six
segments) on a connection whose program sets no buffer size. On a
gigabit LAN that holds any download to about 190 Mbit/s, whatever the
card (the sender shows `snd_wnd:8760` and `rwnd_limited` 100% in `ss
-tin`).

`DefaultRcvWindow` under
`HKLM\System\CurrentControlSet\Services\VxD\MSTCP` (a string value,
Microsoft KB 158474) sets the window. The kit's `TCPWIN.REG` sets it to
64240 (44 segments of 1460 bytes), `TCPDEF.REG` deletes it. 64240 needs
no window scaling: Windows 98 SE ignores `Tcp1323Opts` without the
`VTCP.386` hotfix of KB 239705. It is Windows' setting for every
adapter, so the kit offers the file and does not install it.

## Throughput

Mbit/s on the Q77 board:

| Case | Down (receive) | Up (send) | HTTP get |
| --- | --- | --- | --- |
| default window (8760) | 184 to 193 | 362 to 379 | 186 to 190 |
| `TCPWIN.REG` (64240) | 888 to 893 | 378 to 379 | 869 to 870 |
| 64 KiB socket buffers (`NETTEST -w 65536`) | 896 | 911 | |

With `TCPWIN.REG`, `FTP.EXE` receives at about 106 MB/s and sends at
about 30 MB/s when the disk keeps up. A reset with sends pending in the
middle of a 4 GB upload costs one gap of about 7 s.

In the VM (82574L model, KVM, one vCPU) on an idle host: HTTP get 280
to 367 Mbit/s, `NETTEST` up about 208 and down about 444, UDP round
trip median about 0.2 ms. These rates swing with the host's load.

## The copy path

Both directions copy every frame once: a send into a 2 KiB buffer of
the transmit ring, a receive out of the ring's buffer by the protocol
during the indication. The rings have 256 descriptors each. Copies use
`rep movs` (no SSE in kernel code on Windows 98). A 1514-byte copy
costs a few hundred nanoseconds on the target CPUs, small against an
interrupt and against Windows 98's own copies, and receive reaches
about 890 Mbit/s this way. Copy-free paths (map registers and
scatter/gather for transmit, `NdisMIndicateReceivePacket` for receive)
bring more code and NDIS interfaces of unproven quality on Windows 98.
Revisit the copy path only when a measurement shows the copy, not
Windows' stack, as the limit ([design.md](design.md), direction 3).

## Disk

Without DMA for the disk Windows 98 moves every disk byte by PIO on
the one CPU, and the write-back of its disk cache starves the network
for minutes, whatever the card:

- In the VM, right after a local 100 MiB `COPY /B`, with no network
  involved, a download runs at 1.6 Mbit/s, the next at 62, one two
  minutes later at 182. With DMA the same copy takes 5 s and the
  download after it runs at 356 Mbit/s.
- Pings and UDP probes keep arriving meanwhile (round trips up to 0.6
  s), so the receive path runs and the CPU is busy with the disk.
  `FTP.EXE` can stop reading for over two minutes.
- On the Q77 board an `FTP.EXE` download to disk runs at about 3 MB/s
  in PIO and 22 to 24 MB/s with DMA. In PIO, NDIS also runs
  `MiniportHandleInterrupt` late
  ([windows98-ndis.md](windows98-ndis.md), "The miniport lock, the DPC
  and timers"), and one soak ended with the PC silent.

Turning DMA on is in [development.md](development.md) ("Guest set-up",
"A real PC"). Only transfers that write nothing to disk (`http`,
`nettest`) measure the network.

## Ceilings and ideas

- **Send stays near 375 Mbit/s** with default socket buffers, also
  with `TCPWIN.REG`. A program that asks for 64 KiB buffers sends at
  about 910, so the limit is Windows 98's default send buffer, not the
  driver. No registry setting for it is known.
- **Receive is bound by the TCP window** until `DefaultRcvWindow` is
  raised, then by the wire.
- **Late `MiniportHandleInterrupt`.** NDIS can run it 20 to 250 ms
  late (at every start, in `COMMAND.COM` DOS boxes copying to a share,
  under disk PIO). The driver's 50 ms timer bounds the delay. It shows
  as single late or lost probes, not in throughput.
- **Busy waits at DPC level.** The link-up work and `MiniportReset` run
  at DPC level with bounded waits. Their duration is unmeasured.
- **Candidates only if a measurement asks for them**: multi-packet
  send (`MiniportSendPackets`), larger rings, copy-free receive.

Open items are listed in [ROADMAP.md](../ROADMAP.md).
