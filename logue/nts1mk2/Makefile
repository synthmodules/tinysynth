# #############################################################################
# NTS-1 mkII unit Makefile
#
# The SDK's platform/nts-1_mkii/dummy-osc/Makefile, kept as close to it as
# possible and changed in four places:
#
#   1. the project is ours and may sit outside the SDK, so the paths are
#      relative to this file and every one of them can be overridden;
#   2. hvcc's output is C++ in .cpp files, not the SDK template's .cc, so the
#      C++ rule takes .cpp (logue/v1/Makefile does the same);
#   3. -ffunction-sections -fdata-sections and -Wl,--gc-sections drop the
#      generated C++ a patch never reaches.  LTO is deliberately NOT enabled:
#      the SDK's own Makefile notes that LTO beside -nostartfiles breaks the
#      PLT code for calls into the runtime, and this unit is a shared object;
#   4. only the unit entry points and header are exported.  Hiding everything
#      else and binding archive members at link time shrinks the dynamic
#      symbol table to that list and removes the strings, PLT and GOT entries
#      the C++ tree otherwise publishes -- by far the largest part of an hvcc
#      unit's file.
#
# Everything else -- the Cortex-M7 flags, -shared --entry=0, nano/nosys specs,
# the unit linker script -- is the SDK's.  The linker script, the common
# headers and _unit_base.c are read from the SDK checkout, never copied here:
# the SDK is what defines how a unit is built, and a copy would only drift.
#
# A project is one module:
#   make MODULE=<name> [UNIT_ID=<crc32>] [CMSISDIR=<sdk>/ext/CMSIS/CMSIS]
# logue/build-nts1mk2.sh stages this file and config.mk and runs it in the SDK
# dev-env container.
# #############################################################################

MKFILE_PATH := $(realpath $(lastword $(MAKEFILE_LIST)))

# The project root is this directory: config.mk and build/ live here.
PROJECT_ROOT ?= $(dir $(MKFILE_PATH))

# The SDK's nts-1_mkii directory holds common/ and ld/ next to the project.
PLATFORM_ROOT ?= $(realpath $(PROJECT_ROOT)/..)

COMMON_INC_PATH ?= $(realpath $(PLATFORM_ROOT)/common)
COMMON_SRC_PATH ?= $(realpath $(PLATFORM_ROOT)/common)

INSTALLDIR ?= $(PROJECT_ROOT)

# The toolchain is the dev-env's stock arm-none-eabi (GCC_BIN_PATH=/usr/bin,
# set by /app/nts-1_mkii/environment).  These defaults are the SDK's.
TOOLSDIR ?= $(PROJECT_ROOT)/../../../tools

EXTDIR ?= $(PLATFORM_ROOT)/../../ext

CMSISDIR ?= $(EXTDIR)/CMSIS/CMSIS

LDDIR ?= $(PLATFORM_ROOT)/ld

# #############################################################################
# Project definition
# #############################################################################

include $(PROJECT_ROOT)/config.mk

PROJECT ?= my_unit

# #############################################################################
# Cross compilation
# #############################################################################

MCU := cortex-m7

MCU_MODEL := STM32H725xE

GCC_TARGET := arm-none-eabi-
GCC_BIN_PATH ?= $(TOOLSDIR)/gcc/gcc-arm-none-eabi-10.3-2021.10/bin

CC    := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc
CXXC  := $(GCC_BIN_PATH)/$(GCC_TARGET)g++
LD    := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc
CP    := $(GCC_BIN_PATH)/$(GCC_TARGET)objcopy
AS    := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc -x assembler-with-cpp
AR    := $(GCC_BIN_PATH)/$(GCC_TARGET)ar
OD    := $(GCC_BIN_PATH)/$(GCC_TARGET)objdump
SZ    := $(GCC_BIN_PATH)/$(GCC_TARGET)size
STRIP := $(GCC_BIN_PATH)/$(GCC_TARGET)strip

HEX   := $(CP) -O ihex
BIN   := $(CP) -O binary

RULESPATH := $(LDDIR)
LDSCRIPT := $(LDDIR)/unit.ld
DLIBS := -lc

DADEFS := -D$(MCU_MODEL) -DCORTEX_USE_FPU=TRUE -DARM_MATH_CM7
DDEFS := -D$(MCU_MODEL) -DCORTEX_USE_FPU=TRUE -DARM_MATH_CM7 -D__FPU_PRESENT

COPT := -fPIC -std=c11 -fno-exceptions -fno-builtin -fno-stack-protector
CXXOPT := -fPIC -fno-use-cxa-atexit -fno-threadsafe-statics -std=c++11 \
          -fno-rtti -fno-exceptions -fno-non-call-exceptions

# The wrapper marks the entry points and unit_header visibility("default");
# everything else -- the shim, the generated C++ tree, the newlib objects
# pulled in by -lc -- is hidden.  Without this the dynamic symbol table and its
# strings alone were 13.5 KB of pdnote's file, plus PLT, GOT and relocations.
COPT   += -fvisibility=hidden
CXXOPT += -fvisibility=hidden

LDOPT := -shared --entry=0 -specs=nano.specs -specs=nosys.specs
# The exported entry points are roots of their own: --gc-sections keeps a
# dynamic symbol in a shared object even though nothing inside the unit refers
# to it.
LDOPT += -Wl,--gc-sections
# Bind what is defined here at link time, including the archive members that
# --exclude-libs localises, so no PLT/GOT entry is left for the loader.
LDOPT += -Wl,--exclude-libs,ALL -Wl,-Bsymbolic

CWARN := -W -Wall -Wextra
CXXWARN :=

FPU_OPTS := -mfloat-abi=hard -mfpu=fpv4-sp-d16 -fsingle-precision-constant -fcheck-new

OPT := -g -Os -mlittle-endian -ffunction-sections -fdata-sections
OPT += $(FPU_OPTS)

TOPT := -mthumb -mno-thumb-interwork -DTHUMB_NO_INTERWORKING -DTHUMB_PRESENT

# #############################################################################
# Targets and directories
# #############################################################################

PRODUCT := $(PROJECT).nts1mkiiunit

BUILDDIR := $(PROJECT_ROOT)/build
OBJDIR := $(BUILDDIR)/obj
LSTDIR := $(BUILDDIR)/lst

ASMSRC := $(UASMSRC)
ASMXSRC := $(UASMXSRC)

CSRC := $(UCSRC)
CSRC += $(realpath $(COMMON_SRC_PATH)/_unit_base.c)

CXXSRC := $(UCXXSRC)

vpath %.s $(sort $(dir $(ASMSRC)))
vpath %.S $(sort $(dir $(ASMXSRC)))
vpath %.c $(sort $(dir $(CSRC)))
vpath %.cpp $(sort $(dir $(CXXSRC)))

ASMOBJS := $(addprefix $(OBJDIR)/, $(notdir $(ASMSRC:.s=.o)))
ASMXOBJS := $(addprefix $(OBJDIR)/, $(notdir $(ASMXSRC:.S=.o)))
COBJS := $(addprefix $(OBJDIR)/, $(notdir $(CSRC:.c=.o)))
CXXOBJS := $(addprefix $(OBJDIR)/, $(notdir $(CXXSRC:.cpp=.o)))

OBJS := $(ASMXOBJS) $(ASMOBJS) $(COBJS) $(CXXOBJS)

# ... except the SDK's _unit_base.c, which defines a weak fallback for every
# entry point and for the header.  When two definitions of one symbol meet, the
# linker merges them and the most restrictive visibility wins, so compiling the
# fallbacks hidden would hide the wrapper's strong definitions too and the
# loader would find no unit.  The fallbacks stay default, and the archive
# members -lc pulls in are still localised by --exclude-libs below.
$(OBJDIR)/_unit_base.o: COPT := $(filter-out -fvisibility=hidden,$(COPT))

DINCDIR := $(COMMON_INC_PATH) \
           $(CMSISDIR)/Include

INCDIR := $(patsubst %,-I%,$(DINCDIR) $(UINCDIR))

DEFS := $(DDEFS) $(UDEFS)
ADEFS := $(DADEFS) $(UADEFS)

LIBS := $(DLIBS) $(ULIBS)

LIBDIR := $(patsubst %,-I%,$(DLIBDIR) $(ULIBDIR))

# #############################################################################
# Compiler flags
# #############################################################################

MCFLAGS   := -mcpu=$(MCU)
ODFLAGS   := -x --syms
ASFLAGS   = $(MCFLAGS) -g $(TOPT) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.s=.lst)) $(ADEFS)
ASXFLAGS  = $(MCFLAGS) -g $(TOPT) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.S=.lst)) $(ADEFS)
CFLAGS    = $(MCFLAGS) $(TOPT) $(OPT) $(COPT) $(CWARN) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.c=.lst)) $(DEFS)
CXXFLAGS  = $(MCFLAGS) $(TOPT) $(OPT) $(CXXOPT) $(CXXWARN) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.cpp=.lst)) $(DEFS)
LDFLAGS   := $(MCFLAGS) $(TOPT) $(OPT) -nostartfiles $(LIBDIR) -Wl,-z,max-page-size=128,-Map=$(BUILDDIR)/$(PROJECT).map,--cref,--no-warn-mismatch,--library-path=$(RULESPATH),--script=$(LDSCRIPT) $(LDOPT)

OUTFILES := $(BUILDDIR)/$(PROJECT).elf \
	    $(BUILDDIR)/$(PROJECT).hex \
	    $(BUILDDIR)/$(PROJECT).bin \
	    $(BUILDDIR)/$(PROJECT).dmp \
	    $(BUILDDIR)/$(PROJECT).list

###############################################################################
# Targets
###############################################################################

all: PRE_ALL $(OBJS) $(OUTFILES) POST_ALL
	@echo Done
	@echo

PRE_ALL:

POST_ALL:

$(OBJS): | $(BUILDDIR) $(OBJDIR) $(LSTDIR)

$(BUILDDIR):
	@echo Compiler Options
	@echo $(CC) -c $(CFLAGS) -I. $(INCDIR)
	@echo
	@mkdir -p $(BUILDDIR)

$(OBJDIR):
	@mkdir -p $(OBJDIR)

$(LSTDIR):
	@mkdir -p $(LSTDIR)

$(ASMOBJS) : $(OBJDIR)/%.o : %.s Makefile
	@echo Assembling $(<F)
	@$(AS) -c $(ASFLAGS) -I. $(INCDIR) $< -o $@

$(ASMXOBJS) : $(OBJDIR)/%.o : %.S Makefile
	@echo Assembling $(<F)
	@$(CC) -c $(ASXFLAGS) -I. $(INCDIR) $< -o $@

$(COBJS) : $(OBJDIR)/%.o : %.c Makefile
	@echo Compiling $(<F)
	@$(CC) -c $(CFLAGS) -I. $(INCDIR) $< -o $@

$(CXXOBJS) : $(OBJDIR)/%.o : %.cpp Makefile
	@echo Compiling $(<F)
	@$(CXXC) -c $(CXXFLAGS) -I. $(INCDIR) $< -o $@

$(BUILDDIR)/%.elf: $(OBJS) $(LDSCRIPT)
	@echo Linking $@
	@echo $(LD) $(OBJS) $(LDFLAGS) $(LIBS) -o $@
	@$(LD) $(OBJS) $(LDFLAGS) $(LIBS) -o $@

%.hex: %.elf
	@echo Creating $@
	@$(HEX) $< $@

%.bin: %.elf
	@echo Creating $@
	@$(BIN) $< $@

%.dmp: %.elf
	@echo Creating $@
	@$(OD) $(ODFLAGS) $< > $@
	@echo
	@$(SZ) $<
	@echo

%.list: %.elf
	@echo Creating $@
	@$(OD) -S $< > $@

clean:
	@echo Cleaning
	-rm -fR $(PROJECT_ROOT)/.dep $(BUILDDIR) $(PROJECT_ROOT)/$(PRODUCT)
	@echo Done
	@echo

$(BUILDDIR)/$(PRODUCT): | $(OBJS) $(OUTFILES)
	@echo Making $(BUILDDIR)/$(PRODUCT)
	@cp -a $(BUILDDIR)/$(PROJECT).elf $(BUILDDIR)/$(PRODUCT)
	@$(STRIP) $(BUILDDIR)/$(PRODUCT)

install: $(BUILDDIR)/$(PRODUCT)
	@echo Deploying to $(INSTALLDIR)/$(PRODUCT)
	@mv $(BUILDDIR)/$(PRODUCT) $(INSTALLDIR)/$(PRODUCT)
	@echo Done
	@echo
