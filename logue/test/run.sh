#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Run the host unit's public entry points against real .synthmodule files.
#
#   bash logue/test/run.sh
#
# The unit is armhf and the loader only accepts ARM modules, so this builds
# the harness and the two modules inside the devbuild container and runs the
# result under qemu-arm-static.  That proves the file is found, mapped,
# relocated and read back.  It cannot prove the instrument's loader accepts
# the unit, and it cannot see a stale instruction cache -- the board is still
# the verdict.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-localhost/regroovelizer-devbuild:latest}"

podman run --rm --userns=keep-id \
    -v "$ROOT/..:/w" -w "/w/$(basename "$ROOT")" \
    "$CONTAINER_IMAGE" bash -c '
set -e
CC=arm-linux-gnueabihf-gcc
OUT=build/logue-test
PROGRAMS="$PWD/$OUT/programs"

rm -rf "$OUT"
mkdir -p "$OUT/programs"

# The modules the host is asked to load: the reference synth and the drum
# module with its own note map.
make armhf MODULE=tiny  >/dev/null
make armhf MODULE=drums >/dev/null
# CC is the ARM cross compiler here, so name the native one explicitly for the
# desktop artifact the scan must reject.
make host  MODULE=tiny CC=cc >/dev/null
cp build/tiny/armhf/tiny-armhf.synthmodule   "$OUT/programs/"
cp build/drums/armhf/drums-armhf.synthmodule "$OUT/programs/"
# A file for the wrong architecture must be skipped by the scan, not loaded:
# the loader checks the ELF class and machine before mapping anything.  The
# desktop build is x86-64, which is as wrong as aarch64 would be here.
# HOST_ARCH as the Makefile derives it: the compiler triple, shortened.
HOST_ARCH=$(cc -dumpmachine | sed -e 's/-.*//' \
    -e 's/^armv.*/armhf/' -e 's/^arm$/armhf/')
cp "build/tiny/host/tiny-$HOST_ARCH.synthmodule" "$OUT/programs/"

# Linked statically on purpose.  qemu-arm 7.2 (Debian 12) segfaults inside the
# libc pthread_create of a dynamically linked ARM program -- three lines of
# pthread_create in a program that does nothing else die the same way -- so a
# shared-linked harness never reaches the concurrency test.  Statically
# linked, the same program runs all of it.
$CC -O2 -static -std=c11 -Wall -Wextra -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
    -Iinclude -Iwrap/logue -Ilogue/host -Ilogue/tshost_drumlogue \
    -o "$OUT/host_test" \
    logue/test/host_test.c \
    logue/tshost_drumlogue/header.c \
    logue/tshost_drumlogue/unit.c \
    logue/host/ts_elf.c \
    logue/host/ts_host.c \
    -lm -lpthread

$CC -O2 -static -std=c11 -Wall -Wextra -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
    -Iinclude -Iwrap/logue -Ilogue/host -Ilogue/tshost_microkorg2 \
    -o "$OUT/host_test_mk2" \
    logue/test/host_test_mk2.c \
    logue/tshost_microkorg2/header.c \
    logue/tshost_microkorg2/unit.c \
    logue/host/ts_elf.c \
    logue/host/ts_host.c \
    -lm

echo "--- host_test (drumlogue, qemu-arm) ---"
TINYSYNTH_DIR="$PWD/$OUT/programs" qemu-arm-static "$OUT/host_test"

echo "--- host_test_mk2 (microKORG2, qemu-arm) ---"
TINYSYNTH_DIR="$PWD/$OUT/programs" qemu-arm-static "$OUT/host_test_mk2"
'
