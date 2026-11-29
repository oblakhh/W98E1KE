# Toolchain

What is known about building a Windows 98 SE NDIS miniport with
MinGW-w64 as a cross compiler: the compiler and binutils versions the
project is built with, what in MinGW's NDIS support works and what does
not, every compiler and linker flag of the driver and why, what the
image looks like, and what of all this is proven. How to run the build
is [build.md](build.md), and what Windows 98 SE's NDIS provides is
[windows98-ndis.md](windows98-ndis.md).

Contents: 1. Versions, 2. MinGW's NDIS header and import library, 3. Compiler flags, 4. Linker flags and post-processing, 5. The image, 6. The checks, 7. Proven and unproven.

## 1. Versions

| Where | gcc | binutils | MinGW-w64 headers and libraries |
| --- | --- | --- | --- |
| The build container (`docker/Dockerfile`, Debian trixie), used for releases and CI | 14.2.0, `win32` thread variant (`gcc-mingw-w64-i686-win32`) | 2.44 | 12.0.0 (`mingw-w64-i686-dev`) |
| A native build on Ubuntu, also known to work | 13.2.0, `win32` | 2.45 | 13.0.0 |

Both build the driver without a warning and pass `make test`. Their
images differ (different compilers), but each is reproducible: a
rebuild, also after `make clean`, gives the same bytes. Released drivers
are the container's.

## 2. MinGW's NDIS header and import library

**`ddk/ndis.h` does not compile as an NDIS 5.0 miniport header**
(`NDIS_MINIPORT_DRIVER` and `NDIS50_MINIPORT` defined, MinGW-w64 12.0.0
and 13.0.0):

- `NDIS_REQUEST_TYPE` is defined twice, in `ddk/ndis.h` and in
  `ntddndis.h`, which it includes.
- The prototype of `NdisMWanIndicateReceiveComplete` lacks the comma
  between its two parameters.

Beyond that the header follows the NT DDK, where many NDIS calls are
macros that reach into NT structures or call the kernel and the HAL
(design direction 11). The driver therefore uses a header of its own,
`ndis/ndis5.h`, which declares only what the driver uses, every call as
a function NDIS.SYS exports. Its constants and layouts are MinGW's and
are compared with a repaired copy of MinGW's header on every `make test`
(`ndis/tests/xcheck.py`, section 6). No MinGW DDK header is included in
the driver.

**`libndis.a` works as the import library.** It carries stdcall-decorated
import symbols for `NDIS.SYS` (`__imp__NdisMRegisterMiniport@12`,
`__imp__EthFilterDprIndicateReceive@32`) and records the undecorated
names in the image's import table (`NdisMRegisterMiniport`), which is
what Windows 98 SE's NDIS resolves (windows98-ndis.md "Exports").
Declaring a function `__declspec(dllimport) __stdcall` in our header
binds to these symbols. One exception: `NdisWriteErrorLogEntry` is
`__cdecl` and variadic, but `libndis.a` names its slot
`__imp__NdisWriteErrorLogEntry@0`, which no C declaration produces.
`ndis5.h` declares the slot by that assembler name and calls through it.
Every declaration of `ndis5.h` links. The driver imports 38 functions.

## 3. Compiler flags

`CFLAGS` of the root `Makefile`, for every object of the driver:

| Flag | Why |
| --- | --- |
| `-std=gnu11` | `_Static_assert`, anonymous unions (`LARGE_INTEGER`) |
| `-O2 -march=i686 -mtune=generic` | the target CPUs are far newer, but i686 keeps the code runnable on any CPU Windows 98 SE runs on |
| `-mgeneral-regs-only` | no FPU, MMX or SSE instruction anywhere: Windows 98 does not save that state for kernel code (direction 2) |
| `-mpreferred-stack-boundary=2` | NT and Windows 98 kernel stacks are 4-byte aligned. With no SSE nothing needs more, and the frames stay small |
| `-mno-stack-arg-probe` | no calls to `___chkstk_ms` (a CRT helper) for large frames |
| `-ffreestanding -fno-builtin` | no CRT: gcc assumes no library. The only library functions it may still call (`memcpy`, `memset`, `memmove`, `memcmp` for structure copies and clears) are in `ndis/crt.c` |
| `-fno-stack-protector` | no `__stack_chk_*` (CRT) |
| `-fno-strict-aliasing` | register and NDIS structure accesses through casts |
| `-fno-asynchronous-unwind-tables -fno-unwind-tables` | no `.eh_frame` section |
| `-fno-ident` | no compiler version string in the image |
| `-fno-zero-initialized-in-bss` | with every variable initialised, nothing lands in `.bss` (section 5) |
| `-Wall -Wextra -Wframe-larger-than=1024` | warnings, and one for any stack frame over 1 KiB: the ring-0 stack NDIS calls the driver on is small |
| `-DE1K_BUILD_STR='"$(E1K_BUILD)"'` | the build label (build.md "The version") |

`EXTRA_CFLAGS` adds flags (e.g. `-Werror`).

## 4. Linker flags and post-processing

| Flag | Why |
| --- | --- |
| `-nostdlib` | no CRT start files, no default libraries |
| `-Wl,--subsystem,native` | a driver image (subsystem 1) |
| `-Wl,-e,_DriverEntry@8` | the entry point, `DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING)`, stdcall |
| `-Wl,--image-base,0x10000` | the conventional base of NT drivers. The loader relocates anyway |
| `-Wl,--enable-reloc-section` | base relocations in an executable: a driver is always relocated |
| `-Wl,--disable-dynamicbase,--disable-nxcompat` | no DLL characteristics flags Windows 98 does not know |
| `-Wl,--no-insert-timestamp` | time stamp 0: reproducible images |
| `-Wl,--disable-auto-import,--disable-runtime-pseudo-reloc` | no pseudo-relocations, which need CRT start-up code |
| `-Wl,--file-alignment,0x200 -Wl,--section-alignment,0x1000` | the layout of images from Microsoft's linker |
| `-Wl,--major-os-version,4,...`, `--major-subsystem-version,4,...` | 4.0, as NT 4 era drivers carry |
| `-s` | no symbols |
| `-lndis -lgcc` | `NDIS.SYS` imports, and libgcc only for what gcc calls on its own (64-bit division), linked statically |

After linking, `tools/gen/pe_checksum.py` writes the PE checksum, which
ld leaves 0. NT checks it only for boot drivers and Windows 98 is not
known to check it, but the image carries a correct one as images from
Microsoft's linker do.

The version resource comes from `ndis/w98e1ke.rc` and
`include/version.h` through `i686-w64-mingw32-windres` (`FILEVERSION`
the version as four numbers, `FileVersion` the version and the build label, file type
`VFT_DRV`, subtype `VFT2_DRV_NETWORK`). windres passes the label through
a shell, hence the escaped quotes in its `-D`.

## 5. The image

`W98E1KE.SYS` has the sections `.text`, `.data`, `.rdata`, `.idata`,
`.rsrc` and `.reloc`, PE32 for i386, characteristics executable, 32-bit,
symbols and line numbers stripped (0x30E), subsystem native 4.0, image
base 0x10000, time stamp 0, a correct checksum. It is 145,408 bytes, of
which 64 KiB are the log's ring buffer in `.data` (ndis/design.md
"Log").

**No `.bss`.** gcc puts variables without an initialiser into `.bss`, a
section with no bytes in the file that the loader must allocate and
zero. Whether Windows 98's loader for NDIS miniports does that is not
known, and images from Microsoft's linker of the time fold such data into
`.data`. Every variable of the driver therefore has an initialiser
(`= 0`, `= { 0 }`), and with `-fno-zero-initialized-in-bss` those go to
`.data`. The audit rejects a `.bss` section, so a forgotten initialiser
fails `make test`.

## 6. The checks

`make test` runs, besides the host tests of `core/`:

- **`ndis/tests/xcheck.py`** finds MinGW's `ddk/ndis.h` in the cross
  compiler's include path, writes a copy with the two defects of section
  2 repaired into `build/xcheck/`, compiles a probe against it and one
  against `ndis/ndis5.h` (assembler output only, nothing runs), and
  compares five things. First, every status code, error code, OID,
  packet filter, MAC option, attribute and resource type constant and
  every enumerator `ndis5.h` defines. Second, size and field offsets of
  the miniport characteristics, the resource descriptors and list, the
  configuration parameter and the string. Third, the
  `NDIS_MINIPORT_BLOCK` offsets `E1K_MB_*`. Fourth, `NDIS_BUFFER.Next`
  against `MDL.Next`. Fifth, that the opaque interrupt and timer storage
  is at least NT's size. 160 values agree with MinGW-w64 12.0.0 and
  13.0.0.
- **`tools/gen/check_imports.py`** audits the image:
  - every import is from `NDIS.SYS`, by name, and in Windows 98 SE's list
    (`tools/gen/exports/win98se/ndis.txt`)
  - no TLS directory, no delay-load imports, base relocations present and
    the "relocations stripped" flag clear
  - a 32-bit native executable, not a DLL
  - only the six sections of section 5, none both writable and executable
  - the entry point in `.text`
  - the checksum correct

  It prints one summary line. `--list` prints the imports.

## 7. Proven and unproven

Proven by the build and its checks: the driver compiles and links with
both toolchains of section 1 without a warning. It imports only names
Windows 98 SE's NDIS resolves. Its layouts and constants are MinGW's
(the Windows 2000 DDK's). It contains no FPU, MMX or SSE instruction
(`objdump -d` shows no `xmm`, `mm` or x87 instruction). The one
instruction of the SSE2 generation in it is `clflush` (ndis/design.md
section 13), written as inline assembly and run only when `CPUID`
reports it: a cache-control instruction that reads and writes no FPU,
MMX or SSE register.

Proven on Windows 98 SE, in QEMU and on real hardware:

- NDIS loads the MinGW-built `W98E1KE.SYS` named by the INF's
  `DeviceVxDs`, resolves its `NDIS.SYS` imports by name, applies its
  base relocations and calls `DriverEntry` at the PE entry point. The
  image's headers and its six sections are accepted as they are
  (subsystem native 4.0, checksum set, no `.bss`).
- The image is not loaded at its base 0x10000 but in the system's part
  of the address space (above 0xC0000000), at an address that is not
  page aligned (`__ImageBase` 0xC29C1FA0, for example). Its sections are
  therefore not page aligned in memory either, and the code runs from
  relocated addresses.
- `NdisMRegisterMiniport` with the 96-byte NDIS 5.0 characteristics
  returns `NDIS_STATUS_SUCCESS`, and every import works as `ndis5.h`
  declares it, among them the stdcall handlers NDIS calls (the ISR,
  `MiniportHandleInterrupt`, send, transfer data, the OIDs, reset, halt,
  the shutdown handler) and `NdisMSynchronizeWithInterrupt` with a
  stdcall function.
- The three `NDIS_MINIPORT_BLOCK` offsets, `NDIS_BUFFER.Next` and
  `NDIS_STRING` as Unicode hold on Windows 98 SE (windows98-ndis.md).
- The TSC calibration against PIT channel 2 gives a plausible rate
  (about 3,200 ticks per µs on a 3.2 GHz CPU).

Not proven: that the loader zero-fills or even allocates a `.bss`
section (the image has none), and whether it checks the PE checksum.
