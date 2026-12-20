# Roadmap

What W98E1KE does not do or has not proven yet, as candidates for
future work. Nothing here is promised or scheduled. The verified state
is in [docs/testing.md](docs/testing.md), "Verification status".

## More hardware

- **82577/82578 (pchlan) and I217/I218/I219 (lpt, spt)** as new
  families. The known differences are noted in
  [docs/hw/pch2.md](docs/hw/pch2.md), and the checklist is
  [docs/adding-a-nic.md](docs/adding-a-nic.md). Ring initialization has
  no per-family hook yet.
- **The 82579V** (8086:1503) is in the INF and has never run.
- **A real 82574L.** Its PHY reset and errata (`GCR` bit 27, ASPM, the
  PHY hang check) are not applied.
- **A board whose management engine runs.** The ownership waits, the
  reset block and the write arbiter have run only against the host
  model.
- **More than one adapter.** The lost-DPC timer has four static slots,
  and two adapters have never run together.

## Link

- Forced speed (`ForceLink`) gets no link against an autonegotiating
  port, and a link by parallel detection passes no traffic.
  `mac_to_phy_speed` and manual MDI-X are unconfirmed on hardware.
- Half duplex has never linked, for want of a partner that offers it.
- EEE: the PHY's reset values are unread and the latency with EEE on is
  unmeasured. It could become an Advanced property.
- Flow control is off. `MPC` and `RNBC` after a long receive run have
  not been read.

## Windows 98

- The NDIS.VXD fault on CPUs above about 2.1 GHz (Microsoft's article
  312108) has not been reproduced on real unpatched hardware.
- The hidden device at F0000000 on 7 Series boards: its identity is
  unproven, other boards are not surveyed, and the driver's refusal has
  run only against the host model.
- IRQ steering on other 6 and 7 Series chipsets: the documented
  registry entry names the Q77 alone. The others need their own ID in an
  entry and a board to test it on.
- `E1KLOG.EXE` has nothing to show when the driver is not loaded. The
  driver could leave the reason of a failed start in the registry.
- `DelReg` over registry entries that are present has not been observed.
- Why the VMM global event that runs the DPC is late while the disk
  works in PIO mode.
- A polled fallback through an NDIS timer for boards without usable IRQ
  routing.

## Performance

- Send throughput stays near 375 Mbit/s with default socket buffers.
- The duration of the link-up work and of `MiniportReset` at DPC level
  is unmeasured.
- Copy-free paths, multi-packet send and other ring sizes, only if a
  measurement asks for them ([docs/performance.md](docs/performance.md)).

## Tests not yet run

- A soak of 24 h, and the statistics OIDs read after a long run.
- Physical cable pulls (the link drops so far are a switch port set
  down and up), and a PHY that is powered down at start.
- `E1KPM.EXE` after a real hang with the driver running.
- The kit installed on real hardware by its README alone.

## Not planned

MSI (Windows 98 has none), checksum and segmentation offload (its
TCP/IP never asks), Wake-on-LAN, jumbo frames, VLAN tagging and
real-mode DOS drivers. Packet-driver shims for DOS boxes are untested.
