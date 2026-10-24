#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Drive the host engine's portable-module path under qemu-arm.
#
#   bash logue/test/run-wasm.sh
#   WAMR_DIR=/path/to/wasm-micro-runtime bash logue/test/run-wasm.sh
#
# This is the wasm half of logue/test/run.sh: it cross-builds WAMR's fast
# interpreter with the devbuild container's arm-linux-gnueabihf- compiler,
# links logue/test/wasm_test.c against ts_host.c and ts_wasm_module.c, and runs
# the result under qemu-arm-static against the portable builds.  The drumlogue
# unit uses exactly this code and this kind of libvmlib, so a PASS here is the
# adapter and the ARM interpreter, not just the desktop build.
#
# The wasm builds must exist first -- this container has no wasm compiler.
#
#   make wasm MODULE=tiny && make wasm MODULE=drums
#   make wasm MODULE=pdwave && make wasm MODULE=pdnote
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-localhost/regroovelizer-devbuild:latest}"
WAMR_DIR="${WAMR_DIR:-$HOME/Projects/gbraad-music/regine-wasm/native/wamr}"

if [ ! -d "$WAMR_DIR/core/iwasm" ]; then
    echo "Error: no WAMR checkout at $WAMR_DIR" >&2
    echo "       Set WAMR_DIR to the tree holding core/iwasm and core/shared." >&2
    exit 1
fi

missing=
for module in tiny drums pdwave pdnote; do
    [ -f "$ROOT/build/$module/wasm/$module-wasm.synthmodule" ] ||
        missing="$missing $module"
done
if [ -n "$missing" ]; then
    echo "Error: no wasm build for:$missing" >&2
    echo "       Run: make wasm MODULE=<name> first (needs clang + wasm-ld)." >&2
    exit 1
fi

podman run --rm --userns=keep-id \
    -v "$ROOT/..:/w" -w "/w/$(basename "$ROOT")" \
    -v "$WAMR_DIR:/wamr:ro" \
    -v "$SCRIPT_DIR/../build-wamr-arm.sh:/build-wamr-arm.sh:ro" \
    "$CONTAINER_IMAGE" bash -c '
set -e
export CROSS_COMPILE=arm-linux-gnueabihf-
export WAMR_ROOT=/wamr WAMR_OUT=/tmp/wamr-arm
bash /build-wamr-arm.sh

OUT=build/logue-test
PROGRAMS="$PWD/$OUT/wasm-programs"
rm -rf "$PROGRAMS"
mkdir -p "$PROGRAMS"
for module in tiny drums pdwave pdnote; do
    cp "build/$module/wasm/$module-wasm.synthmodule" "$PROGRAMS/"
done

arm-linux-gnueabihf-gcc -O2 -std=c11 -Wall -Wextra \
    -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -DTS_HOST_WASM=1 \
    -Iinclude -Ilogue/host -Iwrap/wasm -I/wamr/core/iwasm/include \
    -o "$OUT/wasm_test" \
    logue/test/wasm_test.c \
    logue/host/ts_host.c \
    logue/host/ts_wasm_module.c \
    logue/host/ts_elf.c \
    /tmp/wamr-arm/libvmlib.a -lpthread -lm

echo "--- wasm_test (drumlogue host engine, qemu-arm) ---"
TINYSYNTH_DIR="$PROGRAMS" \
    qemu-arm-static -L /usr/arm-linux-gnueabihf "$OUT/wasm_test"
'
