##############################################################################
# Project Configuration
#

PROJECT := tshost
PROJECT_TYPE := synth

##############################################################################
# Sources
#

# C sources.  header.c is the panel; unit.c is the drumlogue callbacks; the two
# ts_* files are the shared engine, mounted read-only at HOST_PATH and compiled
# into the unit the same way any other source is.
CSRC = header.c
CSRC += unit.c
CSRC += $(HOST_PATH)/ts_elf.c
CSRC += $(HOST_PATH)/ts_host.c
CXXSRC =

ASMSRC =
ASMXSRC =

##############################################################################
# Include Paths
#

# HOST_PATH, TS_INCLUDE and TS_WRAP are named by build-drumlogue.sh rather
# than baked in, so the same unit builds from this directory and from a
# container that mounted the repository somewhere else.
UINCDIR = $(HOST_PATH)
UINCDIR += $(TS_INCLUDE)
UINCDIR += $(TS_WRAP)

##############################################################################
# Library Paths
#

ULIBDIR =

##############################################################################
# Libraries
#

ULIBS  = -lm
ULIBS += -lc

##############################################################################
# Macros
#

# -std=c11 turns off the POSIX declarations (scandir, mmap, getenv's friends)
# that the loader and the directory scan need.
UDEFS = -D_GNU_SOURCE
# On 32-bit ARM a plain readdir() fails with EOVERFLOW as soon as an inode
# number does not fit 32 bits -- which the device's filesystem can hand out.
# LFS makes scandir use scandir64, and is why a scan is not empty there.
UDEFS += -D_FILE_OFFSET_BITS=64

##############################################################################
# Portable modules (optional)
#
# A portable build is wasm contents in a .synthmodule file, named
# <name>-wasm.synthmodule.  ts_host.c tells it from the native build of the
# same module by the first four bytes of the file, not by its name.
#

# A unit built without TS_HOST_WASM loads only native .synthmodule files and
# does not need WAMR.  build-drumlogue.sh sets these when it is asked for the
# portable format: WAMR_INC is the directory holding wasm_export.h, and
# WAMR_LIBDIR/WAMR_LIBS name a libvmlib built for the same target.
ifneq ($(strip $(TS_HOST_WASM)),)
CSRC += $(HOST_PATH)/ts_wasm_module.c
UINCDIR += $(TS_WASM) $(WAMR_INC)
ULIBDIR += $(WAMR_LIBDIR)
ULIBS += $(WAMR_LIBS)
UDEFS += -DTS_HOST_WASM=1
endif

##############################################################################
# Diagnostics (optional)
#
# DIAG=1 builds a unit that writes what it saw -- the scan and its errors, the
# selection, the cost of a render block, the gates that arrived -- to
# /var/lib/drumlogued/userfs/Programs/tshost.log, which the userfs export
# shows.  A round trip to the instrument is expensive; a build that cannot say
# why it was silent costs two of them.
ifneq ($(strip $(TS_DIAG)),)
UDEFS += -DTH_DIAG=1
endif
