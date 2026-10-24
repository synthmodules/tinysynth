# #############################################################################
# Logue SDK v1 oscillator Makefile — NTS-1 mkI, prologue and minilogue xd
#
# The SDK ships one copy of this file per platform directory
# (platform/*/waves/Makefile) and the three copies are identical except for
# MCU_MODEL and PKGARCH:
#
#   PLATFORMDIR (basename)   MCU_MODEL      package        device
#   nutekt-digital           STM32F446xE    .ntkdigunit    NTS-1 mkI
#   prologue                 STM32F401xC    .prlgunit      prologue
#   minilogue-xd             STM32F401xC    .mnlgxdunit    minilogue xd
#
# A project inside the SDK gets the right copy by virtue of where it sits.  A
# project outside it (this one) has one Makefile, so those two values are
# derived from PLATFORMDIR instead — the variable that already says which
# platform directory the API headers come from, and the one logue/build-v1.sh
# sets to pick the device.  PLATFORMDIR unset means the SDK's default, the
# NTS-1.
#
# The template and the linker script are not copied into this directory: they
# are taken from the platform's own waves project ($(PLATFORMDIR)/waves/), so
# this project cannot carry a stale copy of the SDK's.  The three platforms'
# tpl/_unit.c, ld/userosc.ld, ld/rules.ld and ld/osc_api.syms are
# byte-identical (checked with md5sum, 2026-10-24), which is why one path can
# serve all three; only MCU_MODEL and PKGARCH differ, and both are derived
# below.
#
# The payloads are one build of one source.  They differ in one byte — the
# platform id in the hook table, which comes from the platform's own
# inc/userprg.h (USER_TARGET_PLATFORM) and not from this file at all.  The
# manifest is the one thing the build cannot derive, so logue/build-v1.sh
# generates it from the module's config.h and rewrites its "platform" field in
# the staged copy.
# #############################################################################

PLATFORMDIR ?= $(abspath ..)

PROJECTDIR ?= $(abspath .)

INSTALLDIR ?= $(PROJECTDIR)

TOOLSDIR ?= $(PLATFORMDIR)/../../tools

EXTDIR ?= $(PLATFORMDIR)/../ext

CMSISDIR ?= $(EXTDIR)/CMSIS/CMSIS

# The SDK's own template and linker script for this platform.  See the note at
# the top: they are identical across the three, and read rather than copied.
TPL ?= $(PLATFORMDIR)/waves/tpl

LDDIR ?= $(PLATFORMDIR)/waves/ld

ZIP ?= /usr/bin/zip
ZIP_ARGS := -r -m -q

# #############################################################################
# Include project specific definition
# #############################################################################

include ./project.mk

# #############################################################################
# configure cross compilation
# #############################################################################

MCU := cortex-m4

# Derived from PLATFORMDIR rather than hardcoded: see the note at the top.
ifeq ($(notdir $(PLATFORMDIR)),prologue)
  MCU_MODEL := STM32F401xC
else ifeq ($(notdir $(PLATFORMDIR)),minilogue-xd)
  MCU_MODEL := STM32F401xC
else
  MCU_MODEL := STM32F446xE
endif

GCC_TARGET := arm-none-eabi-
GCC_BIN_PATH ?= $(TOOLSDIR)/gcc/gcc-arm-none-eabi-5_4-2016q3/bin

CC   := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc
CXXC := $(GCC_BIN_PATH)/$(GCC_TARGET)g++
LD   := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc
CP   := $(GCC_BIN_PATH)/$(GCC_TARGET)objcopy
AS   := $(GCC_BIN_PATH)/$(GCC_TARGET)gcc -x assembler-with-cpp
AR   := $(GCC_BIN_PATH)/$(GCC_TARGET)ar
OD   := $(GCC_BIN_PATH)/$(GCC_TARGET)objdump
SZ   := $(GCC_BIN_PATH)/$(GCC_TARGET)size

HEX  := $(CP) -O ihex
BIN  := $(CP) -O binary

RULESPATH := $(LDDIR)
LDSCRIPT := $(LDDIR)/userosc.ld
DLIBS := -lm

DADEFS := -D$(MCU_MODEL) -DCORTEX_USE_FPU=TRUE -DARM_MATH_CM4
DDEFS := -D$(MCU_MODEL) -DCORTEX_USE_FPU=TRUE -DARM_MATH_CM4 -D__FPU_PRESENT

COPT := -std=c11 -mstructure-size-boundary=8 $(UCOPT)
CXXOPT := -std=c++11 -fno-rtti -fno-exceptions -fno-non-call-exceptions $(UCXXOPT)

LDOPT := -Xlinker --just-symbols=$(LDDIR)/osc_api.syms

# An hvcc module is C++: bind its own operator delete and libgcc's raise at
# link time instead of leaving PLT entries a firmware loader may not apply.
ifneq ($(HVCC),)
LDOPT += -Wl,-Bsymbolic
endif

CWARN := -W -Wall -Wextra
CXXWARN :=

FPU_OPTS := -mfloat-abi=hard -mfpu=fpv4-sp-d16 -fsingle-precision-constant -fcheck-new

OPT := -g -Os -mlittle-endian
OPT += $(FPU_OPTS)

TOPT := -mthumb -mno-thumb-interwork -DTHUMB_NO_INTERWORKING -DTHUMB_PRESENT


# #############################################################################
# set targets and directories
# #############################################################################

# Derived from PLATFORMDIR as well; after the include of project.mk because
# PROJECT comes from there.
ifeq ($(notdir $(PLATFORMDIR)),prologue)
  PKGARCH := $(PROJECT).prlgunit
else ifeq ($(notdir $(PLATFORMDIR)),minilogue-xd)
  PKGARCH := $(PROJECT).mnlgxdunit
else
  PKGARCH := $(PROJECT).ntkdigunit
endif
MANIFEST := manifest.json
PAYLOAD := payload.bin

BUILDDIR := $(PROJECTDIR)/build
OBJDIR := $(BUILDDIR)/obj
LSTDIR := $(BUILDDIR)/lst

ASMSRC := $(UASMSRC)

ASMXSRC := $(UASMXSRC)

CSRC := $(TPL)/_unit.c $(UCSRC)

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

DINCDIR := $(PROJECTDIR)/inc \
           $(PROJECTDIR)/inc/api \
           $(PLATFORMDIR)/inc \
           $(PLATFORMDIR)/inc/dsp \
           $(PLATFORMDIR)/inc/utils \
           $(CMSISDIR)/Include

INCDIR := $(patsubst %,-I%,$(DINCDIR) $(UINCDIR))

DEFS := $(DDEFS) $(UDEFS)
ADEFS := $(DADEFS) $(UADEFS)

LIBS := $(DLIBS) $(ULIBS)

LIBDIR := $(patsubst %,-I%,$(DLIBDIR) $(ULIBDIR))


# #############################################################################
# compiler flags
# #############################################################################

MCFLAGS   := -mcpu=$(MCU)
ODFLAGS	  := -x --syms
ASFLAGS   = $(MCFLAGS) -g $(TOPT) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.s=.lst)) $(ADEFS)
ASXFLAGS  = $(MCFLAGS) -g $(TOPT) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.S=.lst)) $(ADEFS)
CFLAGS    = $(MCFLAGS) $(TOPT) $(OPT) $(COPT) $(CWARN) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.c=.lst)) $(DEFS)
CXXFLAGS  = $(MCFLAGS) $(TOPT) $(OPT) $(CXXOPT) $(CXXWARN) -Wa,-alms=$(LSTDIR)/$(notdir $(<:.cpp=.lst)) $(DEFS)
LDFLAGS   := $(MCFLAGS) $(TOPT) $(OPT) -nostartfiles $(LIBDIR) -Wl,-Map=$(BUILDDIR)/$(PROJECT).map,--cref,--no-warn-mismatch,--library-path=$(RULESPATH),--script=$(LDSCRIPT) $(LDOPT)

OUTFILES := $(BUILDDIR)/$(PROJECT).elf \
	    $(BUILDDIR)/$(PROJECT).hex \
	    $(BUILDDIR)/$(PROJECT).bin \
	    $(BUILDDIR)/$(PROJECT).dmp \
	    $(BUILDDIR)/$(PROJECT).list

###############################################################################
# targets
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
	-rm -fR $(PROJECTDIR)/.dep $(BUILDDIR) $(PROJECTDIR)/$(PKGARCH)
	@echo Done
	@echo

$(BUILDDIR)/$(PKGARCH): | $(OBJS) $(OUTFILES)
	@echo Packaging to $(BUILDDIR)/$(PKGARCH)
	@mkdir -p $(BUILDDIR)/$(PROJECT)
	@cp -a $(PROJECTDIR)/$(MANIFEST) $(BUILDDIR)/$(PROJECT)/
	@cp -a $(BUILDDIR)/$(PROJECT).bin $(BUILDDIR)/$(PROJECT)/$(PAYLOAD)
	@cd $(BUILDDIR) && $(ZIP) $(ZIP_ARGS) $(PROJECT).zip $(PROJECT)
	@mv $(BUILDDIR)/$(PROJECT).zip $(BUILDDIR)/$(PKGARCH)

install: $(BUILDDIR)/$(PKGARCH)
	@echo Deploying to $(INSTALLDIR)/$(PKGARCH)
	@mv $(BUILDDIR)/$(PKGARCH) $(INSTALLDIR)/$(PKGARCH)
	@echo Done
	@echo
