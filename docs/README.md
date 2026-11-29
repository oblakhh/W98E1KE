# Documentation map

The developer documentation of W98E1KE: what each document is for and
where a given kind of fact lives. Users start at the root
[README.md](../README.md) and the kit's
[README](../install/README.md). Everything is written in the present
tense about how things are. The rules for writing are in
[CONTRIBUTING.md](../CONTRIBUTING.md), "Documentation".

## The documents

| File | What it is |
| --- | --- |
| [design.md](design.md) | The design and its principles: goals and scope, the hardware in brief, Windows 98's network stack, the architecture, the data path, interrupts, offloads, DOS boxes, the implementation directions (cited by number in code). |
| [decisions.md](decisions.md) | The decisions with their reasons, by topic. |
| [adding-a-nic.md](adding-a-nic.md) | The checklist for another NIC family of the e1000e line. |
| [hw/pch2.md](hw/pch2.md), [hw/82574.md](hw/82574.md) | The hardware references: the 82579 with the PCH's LAN MAC, and the 82574L with QEMU's model of it. [hw/README.md](hw/README.md) names the pinned reference sources and Intel's documents. |
| [windows98-ndis.md](windows98-ndis.md) | What Windows 98 SE's NDIS provides and does: exports, calls and structures, the miniport lock and DPC, reset, DMA, resources, the INF. |
| [performance.md](performance.md) | Interrupt moderation, Windows 98's TCP window, throughput, the known ceilings and tuning ideas. |
| [toolchain.md](toolchain.md) | MinGW-w64 for a Windows 98 NDIS miniport: versions, flags and why, the image's shape, the checks. |
| [build.md](build.md) | The make targets, the version, the build container, CI and releases. |
| [development.md](development.md) | Setting up: host packages, the Windows 98 SE VM, remote control, a real PC. |
| [testing.md](testing.md) | What counts as evidence, host tests, the VM loop, the network suite, manual checks, a real PC, the kit test, the verification status. |
| [../core/README.md](../core/README.md), [../core/design.md](../core/design.md) | The portable hardware layer: files and tests, and its contracts (the OS interface, rings, filter, link, both families' sequences, the deviations from Intel's code, the register models). |
| [../ndis/README.md](../ndis/README.md), [../ndis/design.md](../ndis/design.md) | The miniport: files and how to read its log, and its contracts (entry points, initialization, memory, interrupts, the data path, OIDs, the registry, reset, the log and the breadcrumbs). |
| [../tools/README.md](../tools/README.md), [../tools/vm/README.md](../tools/vm/README.md) | The test and diagnostic programs, the checkers, and the VM's scripts. |
| [../install/README.md](../install/README.md) | The kit's `README.TXT` for users. |
| [../RELEASE-NOTES.md](../RELEASE-NOTES.md), [../ROADMAP.md](../ROADMAP.md) | What each version brings, and what may come. |
| [../docker/README.md](../docker/README.md), [../ref/README.md](../ref/README.md) | The build container, and the reference clones. |

## Where does a fact live

| Kind of fact | Place |
| --- | --- |
| A register, a sequence, a workaround of the 82579, the PCH or the 82574L | `docs/hw/` |
| What our code does differently from Intel's, and why | `core/design.md` section 10 |
| What Windows 98 SE's NDIS does | `docs/windows98-ndis.md` |
| A toolchain fact (MinGW, the PE image Windows 98 loads) | `docs/toolchain.md` |
| How the project is built, versioned, packaged and released | `docs/build.md` |
| A code contract, invariant or sequence | the code folder's `design.md` |
| A registry setting of the driver, hidden switches included | `ndis/design.md` section 8 |
| Why the project is shaped as it is | `docs/design.md`, with the decision in `docs/decisions.md` |
| A measurement of latency or throughput | `docs/performance.md` |
| What is verified, and on what | `docs/testing.md`, "Verification status" |
| Something not done or not proven | `ROADMAP.md` |
| What users get, the known limitations | `RELEASE-NOTES.md` |
