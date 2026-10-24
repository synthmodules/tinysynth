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
