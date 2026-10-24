# #############################################################################
# Project Customization — tinysynth's logue SDK v1 oscillator wrapper
#
# One project for three devices.  logue/v1/ holds the SDK Makefile and this
# file; the unit itself is wrap/v1/unit.c, compiled from where it lives with
# the module it wraps.  logue/build-v1.sh builds it once per platform,
# nutekt-digital, prologue and minilogue-xd, and packages each as
#
#   bin/<module>.ntkdigunit   NTS-1 mkI
#   bin/<module>.prlgunit     prologue
#   bin/<module>.mnlgxdunit   minilogue xd
#
# Nothing here is copied into the SDK or into a build directory.  The build
# container mounts this tree read-only at /ts, which is why the sources below
# are absolute paths; the staged project directory is only the Makefile, this
# file and the generated manifest.json.
#
# MODULE names the module directory under modules/.  It is required: a v1
# package is one module, and the module's config.h is what its manifest and
# its parameter list are generated from.
#
# The wrapper and the module are both freestanding C99 with no libc: the only
# library is -lm, for a module that uses a float constant.  -lc is deliberately
# absent — nothing here calls malloc, and newlib's allocator is what a unit
# with no heap cannot have.
# #############################################################################

PROJECT ?= $(MODULE)

# The wrapper first, then the module.  $(CSRC) puts the SDK's _unit.c (the hook
# table and _entry) in front of both.
#
# An hvcc module has no module.c: patch.pd was compiled to hv/ and the generic
# shim adapts it.  The SDK Makefile already compiles .cpp, so the generated
# context goes in UCXXSRC; the stubs keep libstdc++ out of the link.  The
# shadow headers in wrap/hvcc/freestanding stand in for libc's, which matters
# more here than on the small-integer modules: the v1 link has only -lm.
UCSRC  = /ts/wrap/v1/unit.c
UINCDIR  = /ts/include
UINCDIR += /ts/wrap/v1
UINCDIR += /ts/modules/$(MODULE)

UDEFS =

HVCC := $(wildcard /ts/modules/$(MODULE)/hv_ids.h)
ifneq ($(HVCC),)
UCSRC  += /ts/wrap/hvcc/ts_hv_module.c
UCSRC  += /ts/wrap/hvcc/ts_hv_arena.c
UCSRC  += /ts/wrap/hvcc/ts_hv_libc.c
UCSRC  += $(wildcard /ts/modules/$(MODULE)/hv/*.c)
UCXXSRC += $(wildcard /ts/modules/$(MODULE)/hv/*.cpp)
UCXXSRC += /ts/wrap/hvcc/ts_hv_bridge.cpp
UCXXSRC += /ts/wrap/hvcc/ts_hv_stubs.cpp
UINCDIR += /ts/modules/$(MODULE)/hv
UINCDIR += /ts/wrap/hvcc
UINCDIR += /ts/wrap/hvcc/freestanding
UDEFS   += -DHV_SIMD_NONE=1 -DHV_SIMD_NEON=0 -DHV_SIMD_SSE=0 \
           -DHV_SIMD_AVX=0 -DHV_BARE_METAL=1 -DNDEBUG
UCOPT   += -fno-builtin -fno-stack-protector
UCXXOPT += -fno-threadsafe-statics -fno-use-cxa-atexit
# The v1 budget counts code, constants, variables, heap and stack in 32 KB;
# LTO and --gc-sections drop the generated C++ a patch never reaches.  The
# same combination the drumlogue build uses (see the top-level Makefile).
UCOPT   += -ffunction-sections -fdata-sections -flto -ffast-math \
           -fomit-frame-pointer
UCXXOPT += -ffunction-sections -fdata-sections -flto -ffast-math \
           -fomit-frame-pointer
else
UCSRC  += /ts/modules/$(MODULE)/module.c
endif

ULIB  = -lm

ifneq ($(HVCC),)
# LTO decisions happen at link time; --gc-sections drops what LTO internalised.
ULIB += -flto -Wl,--gc-sections
endif

ULIBDIR =
