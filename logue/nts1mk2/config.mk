# #############################################################################
# Project definition - tinysynth's NTS-1 mkII oscillator wrapper
#
# One project, one module: the unit links wrap/nts1mk2/unit.c with
# modules/<MODULE>/module.c (or, for an hvcc module, the generated tree) and
# packages it as <MODULE>.nts1mkiiunit.  logue/build-nts1mk2.sh sets MODULE and
# runs the build in the SDK dev-env container; the sources are read from /ts,
# which that script mounts read-only.
#
# UNIT_ID is the unit's id inside the developer id.  It must differ between the
# units this tree builds or an instrument sees two modules in one slot, so the
# build script derives it from the module name unless it is passed in.
# #############################################################################

ifeq ($(MODULE),)
$(error MODULE is required: make MODULE=<name>)
endif

PROJECT := $(MODULE)
PROJECT_TYPE := osc

##############################################################################
# Sources
#

# An hvcc module has no module.c: patch.pd was compiled to hv/ and the generic
# shim adapts it.  The SDK Makefile compiles .cpp, which is what hvcc emits.
UCSRC  = /ts/wrap/nts1mk2/unit.c
UINCDIR  = /ts/include
UINCDIR += /ts/wrap/nts1mk2
UINCDIR += /ts/wrap/logue
UINCDIR += /ts/modules/$(MODULE)

UDEFS =
UNIT_ID ?= 1
UDEFS += -DTS_NTS1MK2_UNIT_ID=$(UNIT_ID)

ifneq ($(DEV_ID),)
UDEFS += -DTS_NTS1MK2_DEV_ID=$(DEV_ID)
endif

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
else
UCSRC  += /ts/modules/$(MODULE)/module.c
endif

##############################################################################
# Libraries
#

# The SDK links -lc itself (DLIBS in the Makefile).  -lm is for a module that
# uses a float constant, as in the v1 project.
ULIBS = -lm
