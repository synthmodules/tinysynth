# tinysynth - a framework for small integer synth modules.
#
#   make MODULE=tiny            native host + checks
#   make check MODULE=tiny      run the checks
#   make new NAME=fmbass        scaffold modules/fmbass from modules/template
#   make list                   show the modules
#   make armhf MODULE=tiny      build/tiny/armhf/tiny-armhf.synthmodule
#   make aarch64 MODULE=tiny    build/tiny/aarch64/tiny-aarch64.synthmodule
#   make wasm MODULE=tiny       build/tiny/wasm/tiny-wasm.synthmodule (portable)
#   make wasmhost WAMR_DIR=...  the WAMR-based host for those files
#   make drumlogue MODULE=tiny  build/tiny/armhf/tiny.drmlgunit
#   make mk2 MODULE=tiny        build/tiny/armhf/tiny.mk2unit
#   make v1 MODULE=tiny         logue SDK v1: bin/tiny.{ntkdigunit,prlgunit,mnlgxdunit}
#   make nts1mk2 MODULE=tiny    NTS-1 mkII: bin/tiny.nts1mkiiunit
#   make v1test                 the v1 wrapper's checks, against modules/tiny
#   make nts1mk2test            the NTS-1 mkII wrapper's checks, same module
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

# The NTS-1 mkII wrapper's check is the same idea: one reference module, so
# the check says something about the wrapper and not about whichever module is
# being built.  Its ABI header lives in wrap/logue and is host-clean.
NTS1MK2TEST_MODULE ?= tiny
NTS1MK2TEST_CFLAGS = $(CFLAGS) -Iinclude -Imodules/$(NTS1MK2TEST_MODULE) \
                     -Iwrap/logue

CC            ?= cc
CXX           ?= c++
CROSS_COMPILE ?=

# The module files carry their architecture in the name.  The drumlogue and
# microKORG2 scan one flat Programs directory, so an armhf and an aarch64 build
# of the same module cannot share a name: the second copy would replace the
# first, and the loader's ELF check ("not a 32-bit little-endian object") is
# then the only thing standing between the player and silence.
#
# The desktop tag comes from the compiler, not uname, so a CC= that builds for
# another machine still names the file for what it contains.  The triples are
# shortened to the names the devices use: arm/armv7 -> armhf, aarch64 -> itself.
HOST_ARCH     ?= $(shell $(CC) -dumpmachine 2>/dev/null | sed \
                   -e 's/-.*//' -e 's/^armv.*/armhf/' -e 's/^arm$$/armhf/')
ARMHF_CC      ?= $(CROSS_COMPILE)arm-linux-gnueabihf-gcc
ARMHF_CXX     ?= $(CROSS_COMPILE)arm-linux-gnueabihf-g++
A64_CC        ?= $(CROSS_COMPILE)aarch64-linux-gnu-gcc
A64_CXX       ?= $(CROSS_COMPILE)aarch64-linux-gnu-g++

# The portable format needs a clang that can target wasm32 and wasm-ld.  The
# Emscripten SDK's upstream/bin is enough; no Emscripten runtime or JS glue is
# used.  Prefer an installed SDK, otherwise use whatever clang is on PATH.
EMSDK          ?= /opt/emsdk
WASM_CC        ?= $(if $(wildcard $(EMSDK)/upstream/bin/clang),\
                    $(EMSDK)/upstream/bin/clang,clang)
WASM_CXX       ?= $(if $(wildcard $(EMSDK)/upstream/bin/clang++),\
                    $(EMSDK)/upstream/bin/clang++,clang++)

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

# A C++ module would otherwise route its own operator delete (and libgcc's
# __aeabi_idiv0 -> raise) through the PLT.  The drumlogue host unit's ELF
# loader applies only R_ARM_RELATIVE, so bind the module's own definitions at
# link time and leave no JUMP_SLOT or GLOB_DAT behind.
HV_LDFLAGS := $(MODLDFLAGS) -Wl,-Bsymbolic
INCFLAGS   := -Iinclude -I$(MODDIR)

OUT       := $(BUILD)/$(MODULE)
HOST_DIR  := $(OUT)/host
ARMHF_DIR := $(OUT)/armhf
CM7_DIR   := $(OUT)/cm7
A64_DIR   := $(OUT)/aarch64
WASM_DIR  := $(OUT)/wasm

HOST_SYNTHMODULE  := $(HOST_DIR)/$(MODULE)-$(HOST_ARCH).synthmodule
ARMHF_SYNTHMODULE := $(ARMHF_DIR)/$(MODULE)-armhf.synthmodule
CM7_SYNTHMODULE   := $(CM7_DIR)/$(MODULE)-cm7.synthmodule
A64_SYNTHMODULE   := $(A64_DIR)/$(MODULE)-aarch64.synthmodule
WASM_MODULE       := $(WASM_DIR)/$(MODULE)-wasm.synthmodule

# An hvcc module is a Pure Data patch: patch.pd, hv_ids.h and the hvcc output
# in hv/.  Its core is C++ (hvcc's C target generates a C++ context), so it is
# built as objects and linked with the C++ driver.  A hand-written module keeps
# the one-command path below.
HVCC   := $(if $(wildcard $(MODDIR)/hv_ids.h),1,0)
HV_DIR := $(MODDIR)/hv
HV_CSRC   := $(wildcard $(HV_DIR)/*.c) wrap/hvcc/ts_hv_arena.c \
             wrap/hvcc/ts_hv_module.c
HV_CXXSRC := $(wildcard $(HV_DIR)/*.cpp) wrap/hvcc/ts_hv_bridge.cpp \
             wrap/hvcc/ts_hv_stubs.cpp
# The libc replacements are only for the -nostdlib module; a host-side test
# links the arena and the generated tree against the host's own libc, so its
# printf and malloc keep working.
HV_HDRS   := $(wildcard $(HV_DIR)/*.h) $(wildcard $(HV_DIR)/*.hpp) \
             $(wildcard wrap/hvcc/*.h) \
             $(wildcard wrap/hvcc/freestanding/*.h)
# $(1) is the per-architecture output directory.
hv_objs = $(addprefix $(1)/hv/, \
            $(addsuffix .o,$(notdir $(basename $(HV_CSRC) $(HV_CXXSRC)))))

MODSRC  := $(MODDIR)/module.c
MODTEST := $(wildcard $(MODDIR)/test.c)
HDRS    := $(wildcard include/*.h) $(MODDIR)/config.h \
           $(if $(filter 1,$(HVCC)),$(HV_HDRS))
TESTDEF := $(if $(MODTEST),-DTS_HAVE_MODULE_TEST)

ifeq ($(HVCC),1)
# Size.  The generated tree is C++ and its context carries machinery a patch
# usually never reaches.  -Os plus LTO plus --gc-sections drops what is not
# reachable, the same combination Boochow's logue SDK generators build with
# (his config.mk adds -Wl,--gc-sections and the SDK Makefile enables LTO).
# -ffast-math matches the SDK's own drumlogue options; the shim does no NaN or
# errno checks.
HV_SIZE     := -Os -ffunction-sections -fdata-sections -flto -ffast-math \
               -fomit-frame-pointer -fstrict-aliasing
HV_LDFLAGS  += -flto -Wl,--gc-sections
# The shim and every generated translation unit see hvcc's expected platform
# macros and, through -isystem, the shadow headers in wrap/hvcc/freestanding
# instead of libc.  The generated tree is C++ for the context and C for the
# signal objects; both are compiled with the same include path.
HV_INC      := $(INCFLAGS) -I$(HV_DIR) -Iwrap/hvcc \
               -isystem wrap/hvcc/freestanding \
               -include wrap/hvcc/ts_hv_prelude.h
HV_CFLAGS   := $(MODFLAGS) $(HV_INC) -fno-builtin -fno-stack-protector \
               -Wno-unused-parameter -Wno-implicit-fallthrough
HV_CXXFLAGS := $(filter-out -std=%,$(MODFLAGS)) $(HV_INC) \
               -fno-stack-protector -fno-exceptions -fno-rtti \
               -fno-threadsafe-statics -fno-use-cxa-atexit \
               -Wno-unused-parameter -Wno-implicit-fallthrough
HV_CFLAGS   += $(HV_SIZE)
HV_CXXFLAGS += $(HV_SIZE)
HOST_HVOBJS  := $(call hv_objs,$(HOST_DIR))
ARMHF_HVOBJS := $(call hv_objs,$(ARMHF_DIR))
A64_HVOBJS   := $(call hv_objs,$(A64_DIR))
WASM_HVOBJS  := $(call hv_objs,$(WASM_DIR))
HOST_HVOBJS_MOD  := $(HOST_HVOBJS) $(HOST_DIR)/hv/ts_hv_libc.o
ARMHF_HVOBJS_MOD := $(ARMHF_HVOBJS) $(ARMHF_DIR)/hv/ts_hv_libc.o
A64_HVOBJS_MOD   := $(A64_HVOBJS) $(A64_DIR)/hv/ts_hv_libc.o
WASM_HVOBJS_MOD  := $(WASM_HVOBJS) $(WASM_DIR)/hv/ts_hv_libc.o
endif

# The wasm module is deliberately feature-constrained: no reference types and
# no overlong call_indirect table index, which keeps it loadable by the older
# WAMR builds we have on hand as well as by current runtimes.  It has no
# imports, so there is no WASI, no libc and no allocator to provide.
WASM_BASE     := --target=wasm32 -mno-reference-types \
                 -mno-call-indirect-overlong -nostdlib -ffreestanding \
                 -fvisibility=hidden -fno-stack-protector
WASM_CFLAGS   := $(WASM_BASE) -O2 -std=c99
WASM_HV_SIZE  := -Os -ffunction-sections -fdata-sections -ffast-math \
                 -fomit-frame-pointer -fstrict-aliasing
WASM_HV_INC   := $(INCFLAGS) -I$(HV_DIR) -Iwrap/hvcc \
                 -isystem wrap/wasm/freestanding \
                 -isystem wrap/hvcc/freestanding \
                 -include wrap/hvcc/ts_hv_prelude.h
WASM_HV_CFLAGS   := $(WASM_BASE) $(WASM_HV_SIZE) $(WASM_HV_INC) \
                    -fno-builtin -Wno-unused-parameter \
                    -Wno-implicit-fallthrough
WASM_HV_CXXFLAGS := $(filter-out -std=%,$(WASM_BASE)) $(WASM_HV_SIZE) \
                    $(WASM_HV_INC) -fno-exceptions -fno-rtti \
                    -fno-threadsafe-statics -fno-use-cxa-atexit \
                    -Wno-unused-parameter -Wno-implicit-fallthrough
WASM_LDFLAGS  := -Wl,--no-entry -Wl,--export-memory -Wl,--gc-sections \
                 -Wl,--strip-all
WASM_EXPORTS  := -Wl,--export=ts_wasm_info_ptr \
                 -Wl,--export=ts_wasm_init -Wl,--export=ts_wasm_reset \
                 -Wl,--export=ts_wasm_render -Wl,--export=ts_wasm_set_param \
                 -Wl,--export=ts_wasm_get_param -Wl,--export=ts_wasm_note_on \
                 -Wl,--export=ts_wasm_note_off \
                 -Wl,--export=ts_wasm_all_notes_off \
                 -Wl,--export=ts_wasm_voice_on \
                 -Wl,--export=ts_wasm_voice_off \
                 -Wl,--export=ts_wasm_voice_pitch \
                 -Wl,--export=ts_wasm_pitch_bend \
                 -Wl,--export=ts_wasm_channel_pressure \
                 -Wl,--export=ts_wasm_aftertouch \
                 -Wl,--export=ts_wasm_gate_on \
                 -Wl,--export=ts_wasm_gate_off \
                 -Wl,--export=ts_wasm_set_tempo \
                 -Wl,--export=ts_wasm_set_env_bypass \
                 -Wl,--export=ts_wasm_param_str

.PHONY: all host check strcheck adapter armhf aarch64 drumlogue mk2 dist list new clean
.PHONY: check-module v1 v1test nts1mk2 nts1mk2test wasm wasmhost trackerhost cm7

all: host check strcheck adapter

host: check-module $(HOST_DIR)/tshost $(HOST_SYNTHMODULE)

check: check-module $(HOST_DIR)/ts_test
	$(HOST_DIR)/ts_test

# The wrappers' readout strings, built natively.  The logue ABI types compile
# on any host; only the cross builds are restricted to 32-bit ARM.
strcheck: check-module $(HOST_DIR)/dlstr_test $(HOST_DIR)/mk2str_test
	$(HOST_DIR)/dlstr_test
	$(HOST_DIR)/mk2str_test

adapter: $(HOST_DIR)/ts_adapter.o

armhf: check-module $(ARMHF_SYNTHMODULE) $(ARMHF_DIR)/tshost

# The Polyend Tracker+ / Mini DSP is a Cortex-M7: Thumb-2 only, hard-float
# VFPv5.  An armhf module is ARM-state ARMv7-A and the M7 cannot execute a
# single instruction of it, so a module for the Tracker is its own build.
# -Bsymbolic keeps internal references bound at link time, so the loader only
# ever sees R_ARM_RELATIVE (the same reason HV_LDFLAGS has it).
CM7_CC     ?= $(CROSS_COMPILE)arm-none-eabi-gcc
CM7_CXX    ?= $(CROSS_COMPILE)arm-none-eabi-g++
CM7_FLAGS  := -mcpu=cortex-m7 -mtune=cortex-m7 -mthumb \
              -mfloat-abi=hard -mfpu=fpv5-sp-d16

cm7: check-module $(CM7_SYNTHMODULE)

# The Tracker host is a loader, not a module.  The device build swaps
# platform_posix.c for platform_tracker.cpp (FatFS, an SDRAM arena, the CMSIS
# cache operations); this target runs the very same loader under qemu-arm,
# because the build machine cannot jump into ARM code itself.
TRACKER_HOST_DIR  := $(BUILD)/trackerhost
TRACKER_HOST_BIN  := $(TRACKER_HOST_DIR)/tracker_host_test
TRACKER_HOST_SRC  := test/tracker_host_test.c wrap/tracker/ts_tracker_host.c \
                     wrap/tracker/ts_tracker_elf.c wrap/tracker/platform_posix.c
TRACKER_HOST_HDRS := $(wildcard include/*.h) $(wildcard wrap/tracker/*.h)
QEMU_ARM ?= qemu-arm-static

$(TRACKER_HOST_DIR):
	@mkdir -p $@

# Static: qemu-arm would otherwise have to find the ARM glibc's loader and
# libraries on paths the host does not have.
$(TRACKER_HOST_BIN): $(TRACKER_HOST_SRC) $(TRACKER_HOST_HDRS) | $(TRACKER_HOST_DIR)
	$(ARMHF_CC) $(CFLAGS) -static $(INCFLAGS) -Iwrap/tracker \
	    -o $@ $(TRACKER_HOST_SRC)

trackerhost: check-module $(ARMHF_SYNTHMODULE) $(TRACKER_HOST_BIN)
	$(QEMU_ARM) $(TRACKER_HOST_BIN) $(ARMHF_DIR)

aarch64: check-module $(A64_SYNTHMODULE)

# The portable artifact: no imports, no WASI, one static instance per wasm
# instance.  Native builds stay the fast path for the instruments.  The file
# is wasm inside, but carries the .synthmodule name the device's Programs
# directory expects; -wasm keeps it from replacing the native build of the
# same module (tiny-armhf.synthmodule, tiny-wasm.synthmodule).
wasm: check-module $(WASM_MODULE)

# The WAMR-based host is optional: WAMR is an external runtime, so its source
# tree and a vmlib built for this host are supplied at build time.
WAMR_LIB ?= $(WAMR_DIR)/build-linux/libvmlib.a
ifeq ($(strip $(WAMR_DIR)),)
wasmhost:
	@echo "set WAMR_DIR=/path/to/wasm-micro-runtime" >&2
	@echo "and WAMR_LIB if the library is not at" >&2
	@echo "  <WAMR_DIR>/build-linux/libvmlib.a" >&2
	@exit 1
else
wasmhost: $(HOST_DIR)/tshost_wasm
endif

drumlogue: check-module $(ARMHF_DIR)/$(MODULE).drmlgunit

mk2: check-module $(ARMHF_DIR)/$(MODULE).mk2unit

# The logue SDK v1 packages are built in the SDK dev-env container and have no
# local artifact: build-v1.sh stages, compiles and copies the three into bin/.
# The argument names a device; omitting it builds all three.
v1:
	MODULE=$(MODULE) bash logue/build-v1.sh $(V1_PLATFORM)

# The NTS-1 mkII unit is built by the SDK's own Cortex-M7 Makefile in the same
# dev-env container; like the v1 packages it lands in bin/ and has no local
# intermediate artifact.  UNIT_ID names the unit inside the developer id and
# defaults to a CRC of the module name.
nts1mk2:
	MODULE=$(MODULE) UNIT_ID=$(UNIT_ID) bash logue/build-nts1mk2.sh

v1test: $(HOST_DIR)/v1_test
	$(HOST_DIR)/v1_test

# The NTS-1 mkII ABI is mirrored in wrap/logue/nts1mk2_unit.h and compiles on
# any host; the wrapper and the reference module are linked into one binary and
# the wrapper's audio is compared with a directly driven module instance.
nts1mk2test: $(HOST_DIR)/nts1mk2_test
	$(HOST_DIR)/nts1mk2_test

dist: host adapter armhf aarch64 drumlogue mk2

check-module:
	@test -f "$(MODDIR)/config.h" || \
	    { echo "no module '$(MODULE)' in modules/" >&2; exit 1; }
	@if [ -f "$(MODDIR)/hv_ids.h" ] && \
	    [ -z "$(wildcard $(HV_DIR)/*.cpp)" ]; then \
	    echo "module '$(MODULE)' is an hvcc module and $(HV_DIR) is missing." >&2; \
	    echo "generate it first: tools/hvcc-module.sh $(MODULE) <HeavyClassName>" >&2; \
	    exit 1; \
	fi

list:
	@ls -1 modules

new:
	@test -n "$(NAME)" || { echo "usage: make new NAME=<name>" >&2; exit 1; }
	bash tools/ts-new.sh "$(NAME)"

clean:
	rm -rf $(BUILD)

$(MODDIR)/config.h:
	@echo "no module '$(MODULE)' in modules/" >&2; exit 1

$(HOST_DIR) $(ARMHF_DIR) $(CM7_DIR) $(A64_DIR) $(WASM_DIR):
	@mkdir -p $@

$(HOST_DIR)/hv $(ARMHF_DIR)/hv $(A64_DIR)/hv $(WASM_DIR)/hv:
	@mkdir -p $@

# --------------------------------------------------------------- native ----

ifeq ($(HVCC),1)
$(HOST_DIR)/hv/%.o: $(HV_DIR)/%.c $(HDRS) | $(HOST_DIR)/hv
	$(CC) $(HV_CFLAGS) -c -o $@ $<

$(HOST_DIR)/hv/%.o: wrap/hvcc/%.c $(HDRS) | $(HOST_DIR)/hv
	$(CC) $(HV_CFLAGS) -c -o $@ $<

$(HOST_DIR)/hv/%.o: $(HV_DIR)/%.cpp $(HDRS) | $(HOST_DIR)/hv
	$(CXX) $(HV_CXXFLAGS) -c -o $@ $<

$(HOST_DIR)/hv/%.o: wrap/hvcc/%.cpp $(HDRS) | $(HOST_DIR)/hv
	$(CXX) $(HV_CXXFLAGS) -c -o $@ $<
endif

ifeq ($(HVCC),0)
$(HOST_SYNTHMODULE): $(MODSRC) $(HDRS) | $(HOST_DIR)
	$(CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(MODSRC) -lgcc
else
$(HOST_SYNTHMODULE): $(HOST_HVOBJS_MOD) $(HDRS) | $(HOST_DIR)
	$(CXX) $(HV_LDFLAGS) -o $@ $(HOST_HVOBJS_MOD) -lgcc
endif

$(HOST_DIR)/tshost: host/tshost.c include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(INCFLAGS) -o $@ $< -ldl -lm

ifeq ($(HVCC),0)
$(HOST_DIR)/ts_test: test/ts_test.c $(MODSRC) $(MODTEST) $(HDRS) | $(HOST_DIR)
	$(CC) $(CFLAGS) $(TESTDEF) $(INCFLAGS) -o $@ test/ts_test.c $(MODSRC) $(MODTEST)
else
$(HOST_DIR)/ts_test.o: test/ts_test.c $(HDRS) | $(HOST_DIR)
	$(CC) $(CFLAGS) $(TESTDEF) $(INCFLAGS) -c -o $@ $<

$(HOST_DIR)/ts_test: $(HOST_DIR)/ts_test.o $(HOST_HVOBJS) | $(HOST_DIR)
	$(CXX) -o $@ $(HOST_DIR)/ts_test.o $(HOST_HVOBJS)
endif

ifeq ($(HVCC),0)
$(HOST_DIR)/dlstr_test: test/wrap_str_test.c wrap/drumlogue/unit.c $(MODSRC) \
                        $(HDRS) wrap/logue/drumlogue_unit.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT $(INCFLAGS) -Iwrap/logue -o $@ \
	    test/wrap_str_test.c wrap/drumlogue/unit.c $(MODSRC)
else
$(HOST_DIR)/dlstr_test: test/wrap_str_test.c wrap/drumlogue/unit.c \
                        $(HOST_HVOBJS) $(HDRS) wrap/logue/drumlogue_unit.h \
                        | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT $(INCFLAGS) -Iwrap/logue -c -o \
	    $(HOST_DIR)/dlstr_test.o test/wrap_str_test.c
	$(CC) $(CFLAGS) -DTS_NO_EXPORT $(INCFLAGS) -Iwrap/logue -c -o \
	    $(HOST_DIR)/dlstr_unit.o wrap/drumlogue/unit.c
	$(CXX) -o $@ $(HOST_DIR)/dlstr_test.o $(HOST_DIR)/dlstr_unit.o \
	    $(HOST_HVOBJS)
endif

ifeq ($(HVCC),0)
$(HOST_DIR)/mk2str_test: test/wrap_str_test.c wrap/microkorg2/unit.c $(MODSRC) \
                         $(HDRS) wrap/logue/microkorg2_unit.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT -DTS_WRAP_MK2 $(INCFLAGS) -Iwrap/logue \
	    -o $@ test/wrap_str_test.c wrap/microkorg2/unit.c $(MODSRC)
else
$(HOST_DIR)/mk2str_test: test/wrap_str_test.c wrap/microkorg2/unit.c \
                         $(HOST_HVOBJS) $(HDRS) wrap/logue/microkorg2_unit.h \
                         | $(HOST_DIR)
	$(CC) $(CFLAGS) -DTS_NO_EXPORT -DTS_WRAP_MK2 $(INCFLAGS) -Iwrap/logue \
	    -c -o $(HOST_DIR)/mk2str_test.o test/wrap_str_test.c
	$(CC) $(CFLAGS) -DTS_NO_EXPORT -DTS_WRAP_MK2 $(INCFLAGS) -Iwrap/logue \
	    -c -o $(HOST_DIR)/mk2str_unit.o wrap/microkorg2/unit.c
	$(CXX) -o $@ $(HOST_DIR)/mk2str_test.o $(HOST_DIR)/mk2str_unit.o \
	    $(HOST_HVOBJS)
endif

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

$(HOST_DIR)/nts1mk2_test: test/nts1mk2_test.c wrap/nts1mk2/unit.c \
                          wrap/logue/nts1mk2_unit.h \
                          modules/$(NTS1MK2TEST_MODULE)/module.c \
                          modules/$(NTS1MK2TEST_MODULE)/config.h \
                          $(wildcard include/*.h) | $(HOST_DIR)
	$(CC) $(NTS1MK2TEST_CFLAGS) -o $@ test/nts1mk2_test.c \
	    wrap/nts1mk2/unit.c modules/$(NTS1MK2TEST_MODULE)/module.c -lm

$(HOST_DIR)/ts_adapter.o: wrap/generic/ts_adapter.c wrap/generic/ts_adapter.h \
                          include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) $(PIC) $(INCFLAGS) -c -o $@ $<

# ---------------------------------------------------------------- armhf ----

ifeq ($(HVCC),1)
$(ARMHF_DIR)/hv/%.o: $(HV_DIR)/%.c $(HDRS) | $(ARMHF_DIR)/hv
	$(ARMHF_CC) $(HV_CFLAGS) $(ARMHF_FLAGS) -c -o $@ $<

$(ARMHF_DIR)/hv/%.o: wrap/hvcc/%.c $(HDRS) | $(ARMHF_DIR)/hv
	$(ARMHF_CC) $(HV_CFLAGS) $(ARMHF_FLAGS) -c -o $@ $<

$(ARMHF_DIR)/hv/%.o: $(HV_DIR)/%.cpp $(HDRS) | $(ARMHF_DIR)/hv
	$(ARMHF_CXX) $(HV_CXXFLAGS) $(ARMHF_FLAGS) -c -o $@ $<

$(ARMHF_DIR)/hv/%.o: wrap/hvcc/%.cpp $(HDRS) | $(ARMHF_DIR)/hv
	$(ARMHF_CXX) $(HV_CXXFLAGS) $(ARMHF_FLAGS) -c -o $@ $<
endif

ifeq ($(HVCC),0)
$(ARMHF_SYNTHMODULE): $(MODSRC) $(HDRS) | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) $(MODLDFLAGS) \
	    -o $@ $(MODSRC) -lgcc
else
$(ARMHF_SYNTHMODULE): $(ARMHF_HVOBJS_MOD) $(HDRS) | $(ARMHF_DIR)
	$(ARMHF_CXX) $(HV_LDFLAGS) $(ARMHF_FLAGS) -o $@ \
	    $(ARMHF_HVOBJS_MOD) -lgcc
endif

$(ARMHF_DIR)/tshost: host/tshost.c include/tinysynth.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(CFLAGS) $(ARMHF_FLAGS) $(INCFLAGS) -o $@ $< -ldl -lm

ifeq ($(HVCC),0)
$(CM7_SYNTHMODULE): $(MODSRC) $(HDRS) | $(CM7_DIR)
	$(CM7_CC) $(MODFLAGS) $(CM7_FLAGS) $(INCFLAGS) -Wl,-Bsymbolic \
	    $(MODLDFLAGS) -o $@ $(MODSRC) -lgcc
else
# hvcc's generated core is C++ and needs the matching Cortex-M7 C++ driver;
# until that path is wired the module stays a compiled-in engine.
$(CM7_SYNTHMODULE): check-module
	@echo "module '$(MODULE)' is an hvcc module: no cm7 build yet" >&2
	@exit 1
endif

ifeq ($(HVCC),0)
$(ARMHF_DIR)/$(MODULE).drmlgunit: wrap/drumlogue/unit.c $(MODSRC) $(HDRS) \
                                  wrap/logue/drumlogue_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ \
	    wrap/drumlogue/unit.c $(MODSRC) -lgcc
else
$(ARMHF_DIR)/$(MODULE).drmlgunit: wrap/drumlogue/unit.c $(ARMHF_HVOBJS_MOD) \
                                  $(HDRS) wrap/logue/drumlogue_unit.h \
                                  | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT $(INCFLAGS) \
	    -Iwrap/logue -c -o $(ARMHF_DIR)/drumlogue_unit.o \
	    wrap/drumlogue/unit.c
	$(ARMHF_CXX) $(HV_LDFLAGS) $(ARMHF_FLAGS) -o $@ \
	    $(ARMHF_DIR)/drumlogue_unit.o $(ARMHF_HVOBJS_MOD) -lgcc
endif

ifeq ($(HVCC),0)
$(ARMHF_DIR)/$(MODULE).mk2unit: wrap/microkorg2/unit.c $(MODSRC) $(HDRS) \
                                wrap/logue/microkorg2_unit.h | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT \
	    $(INCFLAGS) -Iwrap/logue $(MODLDFLAGS) -o $@ \
	    wrap/microkorg2/unit.c $(MODSRC) -lgcc
else
$(ARMHF_DIR)/$(MODULE).mk2unit: wrap/microkorg2/unit.c $(ARMHF_HVOBJS_MOD) \
                                $(HDRS) wrap/logue/microkorg2_unit.h \
                                | $(ARMHF_DIR)
	$(ARMHF_CC) $(MODFLAGS) $(ARMHF_FLAGS) -DTS_NO_EXPORT $(INCFLAGS) \
	    -Iwrap/logue -c -o $(ARMHF_DIR)/mk2unit.o wrap/microkorg2/unit.c
	$(ARMHF_CXX) $(HV_LDFLAGS) $(ARMHF_FLAGS) -o $@ \
	    $(ARMHF_DIR)/mk2unit.o $(ARMHF_HVOBJS_MOD) -lgcc
endif

# -------------------------------------------------------------- aarch64 ----

ifeq ($(HVCC),1)
$(A64_DIR)/hv/%.o: $(HV_DIR)/%.c $(HDRS) | $(A64_DIR)/hv
	$(A64_CC) $(HV_CFLAGS) -c -o $@ $<

$(A64_DIR)/hv/%.o: wrap/hvcc/%.c $(HDRS) | $(A64_DIR)/hv
	$(A64_CC) $(HV_CFLAGS) -c -o $@ $<

$(A64_DIR)/hv/%.o: $(HV_DIR)/%.cpp $(HDRS) | $(A64_DIR)/hv
	$(A64_CXX) $(HV_CXXFLAGS) -c -o $@ $<

$(A64_DIR)/hv/%.o: wrap/hvcc/%.cpp $(HDRS) | $(A64_DIR)/hv
	$(A64_CXX) $(HV_CXXFLAGS) -c -o $@ $<
endif

ifeq ($(HVCC),0)
$(A64_SYNTHMODULE): $(MODSRC) $(HDRS) | $(A64_DIR)
	$(A64_CC) $(MODFLAGS) $(INCFLAGS) $(MODLDFLAGS) -o $@ $(MODSRC) -lgcc
else
$(A64_SYNTHMODULE): $(A64_HVOBJS_MOD) $(HDRS) | $(A64_DIR)
	$(A64_CXX) $(HV_LDFLAGS) -o $@ $(A64_HVOBJS_MOD) -lgcc
endif

# ----------------------------------------------------------------- wasm ----

# A hand-written module is one C file plus the adapter.  An hvcc module is the
# generated tree and the same shim the native builds use, with the two C++
# headers wasm32 has no libc++ for supplied by wrap/wasm/freestanding.
ifeq ($(HVCC),0)
$(WASM_MODULE): wrap/wasm/unit.c $(MODSRC) $(HDRS) | $(WASM_DIR)
	$(WASM_CC) $(WASM_CFLAGS) $(INCFLAGS) $(WASM_LDFLAGS) $(WASM_EXPORTS) \
	    -o $@ wrap/wasm/unit.c $(MODSRC)
else
$(WASM_DIR)/hv/%.o: $(HV_DIR)/%.c $(HDRS) | $(WASM_DIR)/hv
	$(WASM_CC) $(WASM_HV_CFLAGS) -c -o $@ $<

$(WASM_DIR)/hv/%.o: wrap/hvcc/%.c $(HDRS) | $(WASM_DIR)/hv
	$(WASM_CC) $(WASM_HV_CFLAGS) -c -o $@ $<

$(WASM_DIR)/hv/%.o: $(HV_DIR)/%.cpp $(HDRS) | $(WASM_DIR)/hv
	$(WASM_CXX) $(WASM_HV_CXXFLAGS) -c -o $@ $<

$(WASM_DIR)/hv/%.o: wrap/hvcc/%.cpp $(HDRS) | $(WASM_DIR)/hv
	$(WASM_CXX) $(WASM_HV_CXXFLAGS) -c -o $@ $<

$(WASM_DIR)/hv/unit.o: wrap/wasm/unit.c $(HDRS) | $(WASM_DIR)/hv
	$(WASM_CC) $(WASM_HV_CFLAGS) -c -o $@ $<

$(WASM_MODULE): $(WASM_DIR)/hv/unit.o $(WASM_HVOBJS_MOD) $(HDRS) | $(WASM_DIR)
	$(WASM_CXX) $(WASM_BASE) $(WASM_LDFLAGS) $(WASM_EXPORTS) -o $@ \
	    $(WASM_DIR)/hv/unit.o $(WASM_HVOBJS_MOD)
endif

ifneq ($(strip $(WAMR_DIR)),)
$(HOST_DIR)/tshost_wasm: host/tshost_wasm.c wrap/wasm/ts_wasm.h \
                         include/tinysynth.h | $(HOST_DIR)
	$(CC) $(CFLAGS) -Iinclude -Iwrap/wasm \
	    -I$(WAMR_DIR)/core/iwasm/include -o $@ $< $(WAMR_LIB) \
	    -lm -lpthread -ldl
endif
