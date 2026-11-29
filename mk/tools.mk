# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# tools.mk - the test programs (tools/README.md), included by the root
# Makefile:
#
#   make tools        build/tools/NETTEST.EXE, E1KLOG.EXE, DEVCYCL.EXE, E1KWD.EXE, PCISCAN.EXE
#                     and PEEK.EXE, audited against Windows 98 SE's KERNEL32.DLL, WSOCK32.DLL,
#                     ADVAPI32.DLL, CFGMGR32.DLL and USER32.DLL (tools/gen/check_win32.py);
#                     E1KPM.EXE and DPMIMAP.EXE if Open Watcom is there
#   make e1kpm        build/tools/E1KPM.EXE (16-bit DOS, Open Watcom in $(WATCOM))
#   make dpmimap      build/tools/DPMIMAP.EXE (Win16, Open Watcom)
#   make tools-test   make tools, then tools/linux/selftest.sh (the host
#                     programs against each other on 127.0.0.1)
#
# `make test` runs tools-audit (the build and the import audit of the guest
# programs), hwdump-test (tools/linux/hwdump.py selftest), pmscan-test
# (E1KPM's search, on the host). NETTEST.EXE and E1KLOG.EXE are ordinary Win32 console programs,
# not kernel code: no C runtime (entry start, -nostartfiles -nodefaultlibs),
# x87 only (-mno-sse); NETTEST imports from KERNEL32 and WSOCK32 (Winsock 1.1)
# only, E1KLOG from KERNEL32 and ADVAPI32 only; DEVCYCL.EXE is a GUI-subsystem
# program without a window, from KERNEL32 and CFGMGR32 only, E1KWD.EXE (the
# revert without the network) the same from KERNEL32 and USER32;
# PCISCAN.EXE (KERNEL32, ADVAPI32) and PEEK.EXE (KERNEL32) are the read-only
# diagnostics for a device hidden behind a BAR, with DPMIMAP.EXE (Win16).

TOOLS_OUT    := $(B)/tools
NETTEST_EXE  := $(TOOLS_OUT)/NETTEST.EXE
E1KLOG_EXE   := $(TOOLS_OUT)/E1KLOG.EXE
DEVCYCL_EXE  := $(TOOLS_OUT)/DEVCYCL.EXE
E1KWD_EXE    := $(TOOLS_OUT)/E1KWD.EXE
PCISCAN_EXE  := $(TOOLS_OUT)/PCISCAN.EXE
PEEK_EXE     := $(TOOLS_OUT)/PEEK.EXE
WIN32_EXES   := $(NETTEST_EXE) $(E1KLOG_EXE) $(DEVCYCL_EXE) $(E1KWD_EXE) $(PCISCAN_EXE) $(PEEK_EXE)
TOOLS_CFLAGS := -std=gnu11 -O2 -march=i686 -mno-sse -mfpmath=387 \
	-fno-asynchronous-unwind-tables -fno-ident -fno-builtin \
	-Wall -Wextra -Wno-cast-function-type
TOOLS_LDFLAGS := -nostartfiles -nodefaultlibs -Wl,-e,_start@0 \
	-Wl,--subsystem,console:4.0 -Wl,--major-os-version,4,--minor-os-version,0 \
	-Wl,--disable-dynamicbase,--disable-nxcompat,--no-insert-timestamp -s
TOOLS_LDLIBS := -lwsock32 -lkernel32 -lgcc
TOOLS_GUI_LDFLAGS := $(subst console:4.0,windows:4.0,$(TOOLS_LDFLAGS))
AUDIT_WIN32  = $(PYTHON) -I tools/gen/check_win32.py check $@ --exports tools/gen/exports/win98se --dlls

$(DEVCYCL_EXE): tools/win98/devcycle/devcycle.c tools/gen/check_win32.py \
		tools/gen/exports/win98se/kernel32.txt tools/gen/exports/win98se/cfgmgr32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -o $@ $< $(TOOLS_GUI_LDFLAGS) -lcfgmgr32 -lkernel32 -lgcc
	$(AUDIT_WIN32) kernel32,cfgmgr32

# E1KWD.EXE, the revert without the network (docs/testing.md "A revert without the network"): GUI, no window
$(E1KWD_EXE): tools/win98/e1kwd/e1kwd.c tools/gen/check_win32.py \
		tools/gen/exports/win98se/kernel32.txt tools/gen/exports/win98se/user32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -o $@ $< $(TOOLS_GUI_LDFLAGS) -luser32 -lkernel32 -lgcc
	$(AUDIT_WIN32) kernel32,user32

# PCISCAN.EXE and PEEK.EXE: read-only diagnostics (tools/README.md)
$(PCISCAN_EXE): tools/win98/pciscan/pciscan.c tools/gen/check_win32.py \
		tools/gen/exports/win98se/kernel32.txt tools/gen/exports/win98se/advapi32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -o $@ $< $(TOOLS_LDFLAGS) -ladvapi32 -lkernel32 -lgcc
	$(AUDIT_WIN32) kernel32,advapi32

$(PEEK_EXE): tools/win98/pciscan/peek.c tools/gen/check_win32.py tools/gen/exports/win98se/kernel32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -o $@ $< $(TOOLS_LDFLAGS) -lkernel32 -lgcc
	$(AUDIT_WIN32) kernel32

# E1KPM.EXE, the post-mortem after a hang: 16-bit DOS, Open Watcom
# (wcl -bt=dos, large model, 386 instructions); built by `make tools`
# when Open Watcom is there ($(WATCOM)/binl64/wcl), else by `make e1kpm`
WATCOM       ?= /opt/watcom
E1KPM_EXE    := $(TOOLS_OUT)/E1KPM.EXE
E1KPM_SRCS   := tools/dos/e1kpm/e1kpm.c tools/dos/e1kpm/pmscan.h ndis/crumbs.h \
	tools/common/crumbdec.h
HAVE_WATCOM  := $(wildcard $(WATCOM)/binl64/wcl)
# DPMIMAP.EXE, a physical range's linear address for PEEK.EXE: Win16 (NE, so
# check_win32.py does not read it; it imports only KERNEL and USER's Win16
# functions through Open Watcom's libraries)
DPMIMAP_EXE  := $(TOOLS_OUT)/DPMIMAP.EXE

tools: $(WIN32_EXES) $(if $(HAVE_WATCOM),$(E1KPM_EXE) $(DPMIMAP_EXE))

e1kpm: $(E1KPM_EXE)

dpmimap: $(DPMIMAP_EXE)

$(E1KPM_EXE): $(E1KPM_SRCS)
	@mkdir -p $(TOOLS_OUT)/obj
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h \
		wcl -q -bt=dos -ml -3 -ox -wx -we -i=ndis -i=tools/common -i=tools/dos/e1kpm \
		-fo=$(TOOLS_OUT)/obj/ -fe=$@ $<

$(DPMIMAP_EXE): tools/win98/pciscan/dpmimap.c
	@mkdir -p $(TOOLS_OUT)/obj
	WATCOM=$(WATCOM) PATH=$(WATCOM)/binl64:$$PATH INCLUDE=$(WATCOM)/h:$(WATCOM)/h/win \
		wcl -q -bt=windows -bcl=windows -ml -3 -ox -wx -we \
		-fo=$(TOOLS_OUT)/obj/ -fe=$@ $<

# E1KPM's search against a ring written as the driver writes it (host gcc)
PMSCAN_TEST := $(H)/test_pmscan
$(PMSCAN_TEST): tools/dos/e1kpm/test_pmscan.c tools/dos/e1kpm/pmscan.h ndis/crumbs.h \
		tools/common/crumbdec.h core/tests/check.h
	@mkdir -p $(@D)
	$(HOSTCC) $(HOST_CFLAGS) -Indis -Itools/common -Itools/dos/e1kpm -o $@ $<

pmscan-test: $(PMSCAN_TEST)
	./$(PMSCAN_TEST)

$(NETTEST_EXE): tools/win98/nettest/nettest.c tools/gen/check_win32.py \
		tools/gen/exports/win98se/kernel32.txt tools/gen/exports/win98se/wsock32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -o $@ $< $(TOOLS_LDFLAGS) $(TOOLS_LDLIBS)
	$(AUDIT_WIN32) kernel32,wsock32

$(E1KLOG_EXE): tools/win98/e1klog/e1klog.c ndis/crumbs.h tools/common/crumbdec.h \
		tools/gen/check_win32.py \
		tools/gen/exports/win98se/kernel32.txt tools/gen/exports/win98se/advapi32.txt
	@mkdir -p $(@D)
	$(CC) $(TOOLS_CFLAGS) -Indis -Itools/common -o $@ $< $(TOOLS_LDFLAGS) -ladvapi32 -lkernel32 -lgcc
	$(AUDIT_WIN32) kernel32,advapi32

tools-audit: $(WIN32_EXES)

tools-test: tools
	sh tools/linux/selftest.sh

# tools/linux/hwdump.py's decoders against synthetic data, hwdump.sh's syntax
hwdump-test:
	$(PYTHON) -I tools/linux/hwdump.py selftest
	sh -n tools/linux/hwdump.sh

TEST_DEPS += tools-audit hwdump-test pmscan-test

.PHONY: tools tools-audit tools-test hwdump-test e1kpm dpmimap pmscan-test
