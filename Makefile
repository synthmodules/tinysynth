# tinysynth - portable integer synth core.
#
#   make            native host + tests
#   make armhf      build/armhf/tiny.synthmodule   (32-bit armhf)
#   make aarch64    build/aarch64/tiny.synthmodule (64-bit arm)
#   make drumlogue  build/armhf/tiny.drmlgunit
#   make mk2        build/armhf/tiny.mk2unit
#   make dist       everything that the installed toolchains allow
#
# Cross compilers are overridable.  CROSS_COMPILE is a directory prefix, so the
# default names below stay intact:
#   make armhf CROSS_COMPILE=/opt/cross/bin/
# or name the compilers directly:
#   make armhf ARMHF_CC=/opt/cross/bin/arm-linux-gnueabihf-gcc
#
# MIT License.  Copyright (c) 2026 Gerard Braad.

CC            ?= cc
CROSS_COMPILE ?=
ARMHF_CC      ?= $(CROSS_COMPILE)arm-linux-gnueabihf-gcc
A64_CC        ?= $(CROSS_COMPILE)aarch64-linux-gnu-gcc

CFLAGS   ?= -O2 -std=c99 -Wall -Wextra
PIC      ?= -fPIC
BUILD    ?= build

ARMHF_FLAGS := -march=armv7-a -mtune=cortex-a7 -marm \
               -mfloat-abi=hard -mfpu=neon-vfpv4

# The core uses no libc, so build modules freestanding.  This also lets a cross
# toolchain without libc headers produce a module; -lgcc covers 64-bit helper
# calls on 32-bit ARM.
MODFLAGS   := $(CFLAGS) $(PIC) -fvisibility=hidden -ffreestanding
MODLDFLAGS := -shared -nostdlib -Wl,--as-needed
INCFLAGS   := -Iinclude

HOST_DIR  = $(BUILD)/host
ARMHF_DIR = $(BUILD)/armhf
A64_DIR   = $(BUILD)/aarch64

CORE    = src/tinysynth.c
HOST    = host/tshost.c
TEST    = test/ts_test.c
ADAPTER = wrap/generic/ts_adapter.c
DL      = wrap/drumlogue/unit.c
MK2     = wrap/microkorg2/unit.c

.PHONY: all host check adapter armhf aarch64 drumlogue mk2 dist clean

all: host check adapter

host: $(HOST_DIR)/tshost $(HOST_DIR)/tiny.synthmodule

$(HOST_DIR):
	@mkdir -p $@
$(ARMHF_DIR):
	@mkdir -p $@
$(A64_DIR):
	@mkdir -p $@

$(HOST_DIR)/tiny.synthmodule: $(CORE) src/ts_tables.h include/tinysynth.h | $(HOST_DIR)
	$(CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(CORE) -lgcc

$(HOST_DIR)/tshost: $(HOST) include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(INCFLAGS) -o $@ $(HOST) -ldl -lm

$(HOST_DIR)/ts_test: $(TEST) $(CORE) src/ts_tables.h include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -Isrc $(INCFLAGS) -o $@ $(TEST) $(CORE)

$(HOST_DIR)/ts_adapter.o: $(ADAPTER) wrap/generic/ts_adapter.h include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(PIC) $(INCFLAGS) -c -o $@ $(ADAPTER)

check: $(HOST_DIR)/ts_test
	$(HOST_DIR)/ts_test

adapter: $(HOST_DIR)/ts_adapter.o

armhf: $(ARMHF_DIR)/tiny.synthmodule $(ARMHF_DIR)/tshost

$(ARMHF_DIR)/tiny.synthmodule: $(CORE) src/ts_tables.h include/tinysynth.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(CORE) -lgcc

$(ARMHF_DIR)/tshost: $(HOST) include/tinysynth.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(CFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) -o $@ $(HOST) -ldl -lm

aarch64: $(A64_DIR)/tiny.synthmodule

$(A64_DIR)/tiny.synthmodule: $(CORE) src/ts_tables.h include/tinysynth.h | $(A64_DIR)
	$(A64_CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(CORE) -lgcc

drumlogue: $(ARMHF_DIR)/tiny.drmlgunit

$(ARMHF_DIR)/tiny.drmlgunit: $(DL) $(CORE) src/ts_tables.h include/tinysynth.h \
                            wrap/logue/drumlogue_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ $(DL) $(CORE) -lgcc

mk2: $(ARMHF_DIR)/tiny.mk2unit

$(ARMHF_DIR)/tiny.mk2unit: $(MK2) $(CORE) src/ts_tables.h include/tinysynth.h \
                           wrap/logue/microkorg2_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ $(MK2) $(CORE) -lgcc

dist: host adapter armhf aarch64 drumlogue mk2

clean:
	rm -rf $(BUILD)
