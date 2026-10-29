#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build the tinysynth host unit for the drumlogue with the logue SDK container.
#
#   bash logue/build-drumlogue.sh
#   LOGUE_SDK_PATH=/path/to/logue-sdk bash logue/build-drumlogue.sh
#   DEBUG=1 bash logue/build-drumlogue.sh        the SDK's -Og -ggdb3 build
#
#   WASM=1 WAMR_DIR=/path/to/wasm-micro-runtime bash logue/build-drumlogue.sh
#
# The last form also loads portable modules (see wrap/wasm): it builds WAMR's
# fast interpreter for armhf in the same SDK container, then links it into the
# unit.  A portable module is a wasm binary named <name>-wasm.synthmodule, so
# it sits in Programs beside the native build of the same module without
# taking its place; the unit tells the two apart by the file's first bytes.
#
# The unit is one directory plus the shared engine, which is mounted read-only:
#
#   logue/tshost_drumlogue/   header.c, unit.c, config.mk, the SDK's Makefile
#   logue/host/               ts_elf.c, ts_host.c   (the loader and the scan)
#   logue/host/               ts_wasm_module.c      (when WASM=1)
#   include/                  tinysynth.h, ts_readout.h
#   wrap/logue/               drumlogue_unit.h
#
# The Makefile is the SDK's own dummy-synth one, copied in on the first build
# rather than kept here; the SDK is what defines how a unit is compiled, and a
# copy in this repository would only drift from it.
#
# The artifact lands in bin/tshost.drmlgunit.  Copy it to the drumlogue's
# Units/ directory, and put the .synthmodule files you want it to host in
# /var/lib/drumlogued/userfs/Programs/ on the device (that is the device's
# /Programs) -- the userfs export is flat, so nothing goes in a subdirectory.
# A wasm build is a .synthmodule too, named <name>-wasm.synthmodule.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

UNIT=tshost_drumlogue
UNIT_DIR="$SCRIPT_DIR/$UNIT"
ARTIFACT="$UNIT_DIR/tshost.drmlgunit"

WASM="${WASM:-0}"
WAMR_DIR="${WAMR_DIR:-}"
WAMR_BUILD_DIR="$ROOT/build/wamr-armhf"

if [ ! -d "$PLATFORM_PATH/drumlogue" ]; then
    echo "Error: drumlogue platform not found at $PLATFORM_PATH/drumlogue" >&2
    echo "       Set LOGUE_SDK_PATH to your logue-sdk checkout." >&2
    exit 1
fi

if [ "$WASM" = "1" ] && [ ! -d "$WAMR_DIR/core/iwasm" ]; then
    echo "Error: WASM=1 needs WAMR_DIR to a wasm-micro-runtime checkout" >&2
    echo "       (the tree holding core/iwasm and core/shared)." >&2
    exit 1
fi

[ -f "$UNIT_DIR/Makefile" ] ||
    cp "$PLATFORM_PATH/drumlogue/dummy-synth/Makefile" "$UNIT_DIR/Makefile"

mkdir -p "$ROOT/bin"

# The container's user creates build/ and .dep/ inside this directory, and the
# SDK's post-link hook chowns them to the uid it reads off it; USER_ID/GROUP_ID
# name the container's own user so that chown is one it is allowed to make.
chmod 777 "$UNIT_DIR" 2>/dev/null || true

EXTRA_MOUNTS=()
WAMR_STEPS=""
WAMR_MAKE_ARGS=""
if [ "$WASM" = "1" ]; then
    mkdir -p "$WAMR_BUILD_DIR"
    chmod 777 "$WAMR_BUILD_DIR" 2>/dev/null || true
    EXTRA_MOUNTS+=(-v "$WAMR_DIR:/wamr:ro")
    EXTRA_MOUNTS+=(-v "$WAMR_BUILD_DIR:/wamr-build:rw")
    EXTRA_MOUNTS+=(-v "$SCRIPT_DIR/build-wamr-arm.sh:/build-wamr-arm.sh:ro")
    WAMR_STEPS='bash /build-wamr-arm.sh && '
    WAMR_MAKE_ARGS='TS_HOST_WASM=1 TS_WASM=/tswasm WAMR_INC=/wamr/core/iwasm/include WAMR_LIBDIR=/wamr-build WAMR_LIBS="-lvmlib -lpthread"'
fi

# DIAG=1 adds the unit's log (see logue/tshost_drumlogue/config.mk).
DIAG_MAKE_ARGS="${DIAG:+TS_DIAG=1}"

echo "========================================"
echo "Building $UNIT for the drumlogue"
echo "========================================"
echo "Platform:    $PLATFORM_PATH"
echo "Container:   $CONTAINER_IMAGE"
[ "$WASM" = "1" ] && echo "WASM:        $WAMR_DIR"
echo ""

podman run --rm \
    -v "$PLATFORM_PATH:/workspace:rw" \
    -v "$UNIT_DIR:/workspace/drumlogue/$UNIT:rw" \
    -v "$SCRIPT_DIR/host:/tshost:ro" \
    -v "$ROOT/include:/tsinc:ro" \
    -v "$ROOT/wrap/logue:/tswrap:ro" \
    -v "$ROOT/wrap/wasm:/tswasm:ro" \
    "${EXTRA_MOUNTS[@]}" \
    -h logue-sdk \
    "$CONTAINER_IMAGE" \
    /app/cmd_entry bash -c "
        source /app/drumlogue/environment && \
        $WAMR_STEPS cd /workspace/drumlogue/$UNIT && \
        make clean USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap $WAMR_MAKE_ARGS $DIAG_MAKE_ARGS ${DEBUG:+DEBUG=$DEBUG} && \
        make USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap $WAMR_MAKE_ARGS $DIAG_MAKE_ARGS ${DEBUG:+DEBUG=$DEBUG} && \
        make install USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap $WAMR_MAKE_ARGS $DIAG_MAKE_ARGS ${DEBUG:+DEBUG=$DEBUG}
    "

cp "$ARTIFACT" "$ROOT/bin/"

echo ""
echo "✓ bin/tshost.drmlgunit"
ls -l "$ROOT/bin/tshost.drmlgunit"
echo ""
echo "Copy the unit to the drumlogue's Units/ directory, and the"
echo ".synthmodule files you want it to host to"
echo "/var/lib/drumlogued/userfs/Programs/ on the device (flat: no"
echo "subdirectories).  The UNIT knob then lists them by the name each"
echo "module gives itself."
if [ "$WASM" = "1" ]; then
    echo ""
    echo "Portable builds keep their native counterparts: tiny-armhf.synthmodule"
    echo "and tiny-wasm.synthmodule are two entries, told apart by contents."
fi

