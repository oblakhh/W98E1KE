# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# W98E1KE build (docs/build.md; flags explained in docs/toolchain.md)
#
#   make        build/win98/W98E1KE.SYS
#   make test   host tests of core/, the ndis5.h cross-check against
#               MinGW's ndis.h, the import audit of the .SYS, then
#               $(TEST_DEPS) (added by mk/*.mk)
#   make clean  remove build/
#
# E1K_BUILD (environment): a development label appended to the version in
# the log and the version resource, e.g. "-dev.20261125.gabc1234".

CROSS    ?= i686-w64-mingw32-
CC       := $(CROSS)gcc
WINDRES  := $(CROSS)windres
HOSTCC   ?= cc
PYTHON   ?= python3

B   := build
W   := $(B)/win98
O   := $(W)/obj
H   := $(B)/host
SYS := $(W)/W98E1KE.SYS

E1K_BUILD ?=
export E1K_BUILD

# the driver (design direction 2: no CRT, no FPU/SSE, no TLS)
CFLAGS := -std=gnu11 -O2 -march=i686 -mtune=generic \
	-mgeneral-regs-only -mpreferred-stack-boundary=2 -mno-stack-arg-probe \
	-ffreestanding -fno-builtin -fno-stack-protector -fno-strict-aliasing \
	-fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident \
	-fno-zero-initialized-in-bss \
	-Wall -Wextra -Wframe-larger-than=1024 \
	-Iinclude -Icore -Indis \
	-DE1K_BUILD_STR='"$(E1K_BUILD)"' \
	$(EXTRA_CFLAGS)

LDFLAGS := -nostdlib \
	-Wl,--subsystem,native -Wl,-e,_DriverEntry@8 \
	-Wl,--image-base,0x10000 -Wl,--enable-reloc-section \
	-Wl,--disable-dynamicbase,--disable-nxcompat,--no-insert-timestamp \
	-Wl,--disable-auto-import,--disable-runtime-pseudo-reloc \
	-Wl,--file-alignment,0x200 -Wl,--section-alignment,0x1000 \
	-Wl,--major-os-version,4,--minor-os-version,0 \
	-Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
	-s
LDLIBS  := -lndis -lgcc

DRV_SRCS := $(wildcard ndis/*.c) $(wildcard core/*.c) $(wildcard core/hw/*.c)
DRV_OBJS := $(patsubst %.c,$(O)/%.o,$(DRV_SRCS))
DRV_RES  := $(O)/ndis/w98e1ke.res

# host tests: every core/tests/test_*.c, linked with core/ and the models
# (test_fmt truncates on purpose: no -Wformat-truncation)
HOST_CFLAGS := -std=gnu11 -O2 -Wall -Wextra -Wno-format-truncation \
	-Iinclude -Icore -Icore/tests
HOST_SRCS   := $(wildcard core/*.c) $(wildcard core/hw/*.c) \
	$(filter-out core/tests/test_%.c,$(wildcard core/tests/*.c))
HOST_TESTS  := $(patsubst core/tests/%.c,$(H)/%,$(wildcard core/tests/test_*.c))

all: $(SYS)

# E1K_BUILD is compiled in: a stamp that changes only when it does
BUILD_STAMP := $(W)/build-label.txt
$(BUILD_STAMP): FORCE
	@mkdir -p $(@D)
	@printf '%s\n' '$(E1K_BUILD)' | cmp -s - $@ || printf '%s\n' '$(E1K_BUILD)' > $@

$(O)/%.o: %.c $(BUILD_STAMP)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

$(DRV_RES): ndis/w98e1ke.rc include/version.h $(BUILD_STAMP)
	@mkdir -p $(@D)
	$(WINDRES) -Iinclude -DE1K_BUILD_STR='\"$(E1K_BUILD)\"' -O coff -o $@ $<

$(SYS): $(DRV_OBJS) $(DRV_RES) tools/gen/pe_checksum.py
	$(CC) $(LDFLAGS) -o $@ $(DRV_OBJS) $(DRV_RES) $(LDLIBS)
	$(PYTHON) -I tools/gen/pe_checksum.py $@

$(H)/%: core/tests/%.c $(HOST_SRCS) $(wildcard core/*.h core/hw/*.h core/tests/*.h)
	@mkdir -p $(@D)
	$(HOSTCC) $(HOST_CFLAGS) -o $@ $< $(HOST_SRCS)

test: host-tests xcheck audit
	@$(if $(strip $(TEST_DEPS)),$(MAKE) --no-print-directory $(TEST_DEPS))

host-tests: $(HOST_TESTS)
	@set -e; for t in $(HOST_TESTS); do ./$$t; done

xcheck:
	$(PYTHON) -I ndis/tests/xcheck.py --cc $(CC) --out $(B)/xcheck

audit: $(SYS)
	$(PYTHON) -I tools/gen/check_imports.py \
		--exports tools/gen/exports/win98se/ndis.txt $(SYS)

clean:
	rm -rf $(B)

FORCE:

# the build onto the VM's transfer disk as D:\E1K (tools/vm/README.md)
deploy: all
	sh tools/vm/deploy.sh

.PHONY: all test host-tests xcheck audit clean deploy FORCE
.DELETE_ON_ERROR:

-include $(DRV_OBJS:.o=.d)

# kit, docker, check-version (mk/dist.mk) and whatever else plugs in
-include mk/*.mk
