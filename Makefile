# tinysynth - a framework for small integer synth modules.
#
#   make MODULE=tiny            native host + checks
#   make check MODULE=tiny      run the checks
#   make new NAME=fmbass        scaffold modules/fmbass from modules/template
#   make list                   show the modules
#   make armhf MODULE=tiny      build/tiny/armhf/tiny-armhf.synthmodule
#   make aarch64 MODULE=tiny    build/tiny/aarch64/tiny-aarch64.synthmodule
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
A64_DIR   := $(OUT)/aarch64

HOST_SYNTHMODULE  := $(HOST_DIR)/$(MODULE)-$(HOST_ARCH).synthmodule
ARMHF_SYNTHMODULE := $(ARMHF_DIR)/$(MODULE)-armhf.synthmodule
A64_SYNTHMODULE   := $(A64_DIR)/$(MODULE)-aarch64.synthmodule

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
HOST_HVOBJS_MOD  := $(HOST_HVOBJS) $(HOST_DIR)/hv/ts_hv_libc.o
ARMHF_HVOBJS_MOD := $(ARMHF_HVOBJS) $(ARMHF_DIR)/hv/ts_hv_libc.o
A64_HVOBJS_MOD   := $(A64_HVOBJS) $(A64_DIR)/hv/ts_hv_libc.o
endif

.PHONY: all host check strcheck adapter armhf aarch64 drumlogue mk2 dist list new clean
.PHONY: check-module v1 v1test nts1mk2 nts1mk2test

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

aarch64: check-module $(A64_SYNTHMODULE)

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

$(HOST_DIR) $(ARMHF_DIR) $(A64_DIR):
	@mkdir -p $@

$(HOST_DIR)/hv $(ARMHF_DIR)/hv $(A64_DIR)/hv:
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
