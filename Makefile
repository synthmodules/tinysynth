# tinysynth - a framework for small integer synth modules.
#
#   make MODULE=tiny            native host + checks
#   make check MODULE=tiny      run the checks
#   make new NAME=fmbass        scaffold modules/fmbass from modules/template
#   make list                   show the modules
#   make armhf MODULE=tiny      build/tiny/armhf/tiny.synthmodule
#   make aarch64 MODULE=tiny    build/tiny/aarch64/tiny.synthmodule
#   make drumlogue MODULE=tiny  build/tiny/armhf/tiny.drmlgunit
#   make mk2 MODULE=tiny        build/tiny/armhf/tiny.mk2unit
#   make v1 MODULE=tiny         logue SDK v1: bin/tiny.{ntkdigunit,prlgunit,mnlgxdunit}
#   make v1test                 the v1 wrapper's checks, against modules/tiny
#   make dist MODULE=tiny       everything the installed toolchains allow
#
# CROSS_COMPILE is a directory prefix, so the default compiler names stay
# intact:  make armhf CROSS_COMPILE=/opt/cross/bin/
# or name them directly:  make armhf ARMHF_CC=/opt/cross/bin/arm-linux-gnueabihf-gcc
#
# MIT License.  Copyright (c) 2026 Gerard Braad.

MODULE ?= tiny
MODDIR := modules/$(MODULE)

# The v1 wrapper's check runs against the reference module, whatever MODULE is
# being worked on: the sixth parameter there is SUSTAIN and the seventh
# RELEASE, which is what makes the six-parameter cap observable.  See
# test/v1_test.c.
V1TEST_MODULE ?= tiny
# Recursive, so it picks up CFLAGS as it is finally defined rather than as it
# stands here.
V1TEST_CFLAGS = $(CFLAGS) -Iinclude -Imodules/$(V1TEST_MODULE) -Iwrap/v1 -Itest/v1

CC            ?= cc
CROSS_COMPILE ?=
ARMHF_CC      ?= $(CROSS_COMPILE)arm-linux-gnueabihf-gcc
A64_CC        ?= $(CROSS_COMPILE)aarch64-linux-gnu-gcc

CFLAGS   ?= -O2 -std=c99 -Wall -Wextra
PIC      ?= -fPIC
BUILD    ?= build

ARMHF_FLAGS := -march=armv7-a -mtune=cortex-a7 -marm \
               -mfloat-abi=hard -mfpu=neon-vfpv4

# Modules are freestanding: no libc, no DT_NEEDED, so a device's glibc version
# cannot matter.  -ffreestanding also lets a cross toolchain without libc
# headers compile them; -lgcc only provides 64-bit helpers on 32-bit ARM.
MODFLAGS   := $(CFLAGS) $(PIC) -fvisibility=hidden -ffreestanding
MODLDFLAGS := -shared -nostdlib -Wl,--as-needed
INCFLAGS   := -Iinclude -I$(MODDIR)

OUT       := $(BUILD)/$(MODULE)
HOST_DIR  := $(OUT)/host
ARMHF_DIR := $(OUT)/armhf
A64_DIR   := $(OUT)/aarch64

MODSRC  := $(MODDIR)/module.c
MODTEST := $(wildcard $(MODDIR)/test.c)
HDRS    := $(wildcard include/*.h) $(MODDIR)/config.h
TESTDEF := $(if $(MODTEST),-DTS_HAVE_MODULE_TEST)

.PHONY: all host check strcheck adapter armhf aarch64 drumlogue mk2 dist list new clean
.PHONY: check-module v1 v1test

all: host check strcheck adapter

host: check-module $(HOST_DIR)/tshost $(HOST_DIR)/$(MODULE).synthmodule

check: check-module $(HOST_DIR)/ts_test
	$(HOST_DIR)/ts_test

# The wrappers' readout strings, built natively.  The logue ABI types compile
# on any host; only the cross builds are restricted to 32-bit ARM.
strcheck: check-module $(HOST_DIR)/dlstr_test $(HOST_DIR)/mk2str_test
	$(HOST_DIR)/dlstr_test
	$(HOST_DIR)/mk2str_test

adapter: $(HOST_DIR)/ts_adapter.o

armhf: check-module $(ARMHF_DIR)/$(MODULE).synthmodule $(ARMHF_DIR)/tshost

aarch64: check-module $(A64_DIR)/$(MODULE).synthmodule

drumlogue: check-module $(ARMHF_DIR)/$(MODULE).drmlgunit

mk2: check-module $(ARMHF_DIR)/$(MODULE).mk2unit

# The logue SDK v1 packages are built in the SDK dev-env container and have no
# local artifact: build-v1.sh stages, compiles and copies the three into bin/.
# The argument names a device; omitting it builds all three.
v1:
	MODULE=$(MODULE) bash logue/build-v1.sh $(V1_PLATFORM)

v1test: $(HOST_DIR)/v1_test
	$(HOST_DIR)/v1_test

dist: host adapter armhf aarch64 drumlogue mk2

check-module:
	@test -f "$(MODDIR)/config.h" || \
	    { echo "no module '$(MODULE)' in modules/" >&2; exit 1; }

list:
	@ls -1 modules

new:
	@test -n "$(NAME)" || { echo "usage: make new NAME=<name>" >&2; exit 1; }
	bash tools/ts-new.sh "$(NAME)"

clean:
	rm -rf $(BUILD)

$(MODDIR)/config.h:
	@echo "no module '$(MODULE)' in modules/" >&2; exit 1

$(HOST_DIR) $(ARMHF_DIR) $(A64_DIR):
	@mkdir -p $@

# --------------------------------------------------------------- native ----

$(HOST_DIR)/$(MODULE).synthmodule: $(MODSRC) $(HDRS) | $(HOST_DIR)
	$(CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(MODSRC) -lgcc

$(HOST_DIR)/tshost: host/tshost.c include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(INCFLAGS) -o $@ $< -ldl -lm

$(HOST_DIR)/ts_test: test/ts_test.c $(MODSRC) $(MODTEST) $(HDRS) | $(HOST_DIR)
	$(CC) $(CFLAGS) $(TESTDEF) $(INCFLAGS) -o $@ test/ts_test.c $(MODSRC) $(MODTEST)

$(HOST_DIR)/dlstr_test: test/wrap_str_test.c wrap/drumlogue/unit.c $(MODSRC) \
                        $(HDRS) wrap/logue/drumlogue_unit.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT $(INCFLAGS) -Iwrap/logue -o $@ \
	    test/wrap_str_test.c wrap/drumlogue/unit.c $(MODSRC)

$(HOST_DIR)/mk2str_test: test/wrap_str_test.c wrap/microkorg2/unit.c $(MODSRC) \
                         $(HDRS) wrap/logue/microkorg2_unit.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT -DTS_WRAP_MK2 $(INCFLAGS) -Iwrap/logue \
	    -o $@ test/wrap_str_test.c wrap/microkorg2/unit.c $(MODSRC)

# The v1 wrapper is compiled against the SDK's <userosc.h> on a device;
# test/v1/userosc.h stands in for it at the SDK's values, so the wrapper itself
# compiles unmodified off an ARM target.  It is the module's own audio the
# test compares against, so a module change cannot silently move the baseline.
$(HOST_DIR)/v1_test: test/v1_test.c test/v1/userosc.h wrap/v1/unit.c \
                     wrap/v1/ts_v1.h modules/$(V1TEST_MODULE)/module.c \
                     modules/$(V1TEST_MODULE)/config.h \
                     $(wildcard include/*.h) | $(HOST_DIR)
	$(CC) $(V1TEST_CFLAGS) -o $@ test/v1_test.c wrap/v1/unit.c \
	    modules/$(V1TEST_MODULE)/module.c -lm

$(HOST_DIR)/ts_adapter.o: wrap/generic/ts_adapter.c wrap/generic/ts_adapter.h \
                          include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(PIC) $(INCFLAGS) -c -o $@ $<

# ---------------------------------------------------------------- armhf ----

$(ARMHF_DIR)/$(MODULE).synthmodule: $(MODSRC) $(HDRS) | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) $(MODLDFLAGS) \
	    -o $@ $(MODSRC) -lgcc

$(ARMHF_DIR)/tshost: host/tshost.c include/tinysynth.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(CFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) -o $@ $< -ldl -lm

$(ARMHF_DIR)/$(MODULE).drmlgunit: wrap/drumlogue/unit.c $(MODSRC) $(HDRS) \
                                  wrap/logue/drumlogue_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ \
	    wrap/drumlogue/unit.c $(MODSRC) -lgcc

$(ARMHF_DIR)/$(MODULE).mk2unit: wrap/microkorg2/unit.c $(MODSRC) $(HDRS) \
                                wrap/logue/microkorg2_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ \
	    wrap/microkorg2/unit.c $(MODSRC) -lgcc

# -------------------------------------------------------------- aarch64 ----

$(A64_DIR)/$(MODULE).synthmodule: $(MODSRC) $(HDRS) | $(A64_DIR)
	$(A64_CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(MODSRC) -lgcc
