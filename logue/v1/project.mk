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
UCSRC  = /ts/wrap/v1/unit.c
UCSRC += /ts/modules/$(MODULE)/module.c

UINCDIR  = /ts/include
UINCDIR += /ts/wrap/v1
UINCDIR += /ts/modules/$(MODULE)

UDEFS =

ULIB  = -lm

ULIBDIR =
