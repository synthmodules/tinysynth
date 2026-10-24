#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build the tinysynth host unit for the drumlogue with the logue SDK container.
#
#   bash logue/build-drumlogue.sh
#   LOGUE_SDK_PATH=/path/to/logue-sdk bash logue/build-drumlogue.sh
#   DEBUG=1 bash logue/build-drumlogue.sh        the SDK's -Og -ggdb3 build
#
# The unit is one directory plus the shared engine, which is mounted read-only:
#
#   logue/tshost_drumlogue/   header.c, unit.c, config.mk, the SDK's Makefile
#   logue/host/               ts_elf.c, ts_host.c   (the loader and the scan)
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
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

UNIT=tshost_drumlogue
UNIT_DIR="$SCRIPT_DIR/$UNIT"
ARTIFACT="$UNIT_DIR/tshost.drmlgunit"

if [ ! -d "$PLATFORM_PATH/drumlogue" ]; then
    echo "Error: drumlogue platform not found at $PLATFORM_PATH/drumlogue" >&2
    echo "       Set LOGUE_SDK_PATH to your logue-sdk checkout." >&2
    exit 1
fi

[ -f "$UNIT_DIR/Makefile" ] ||
    cp "$PLATFORM_PATH/drumlogue/dummy-synth/Makefile" "$UNIT_DIR/Makefile"

mkdir -p "$ROOT/bin"

# The container's user creates build/ and .dep/ inside this directory, and the
# SDK's post-link hook chowns them to the uid it reads off it; USER_ID/GROUP_ID
# name the container's own user so that chown is one it is allowed to make.
chmod 777 "$UNIT_DIR" 2>/dev/null || true

echo "========================================"
echo "Building $UNIT for the drumlogue"
echo "========================================"
echo "Platform:    $PLATFORM_PATH"
echo "Container:   $CONTAINER_IMAGE"
echo ""

podman run --rm \
    -v "$PLATFORM_PATH:/workspace:rw" \
    -v "$UNIT_DIR:/workspace/drumlogue/$UNIT:rw" \
    -v "$SCRIPT_DIR/host:/tshost:ro" \
    -v "$ROOT/include:/tsinc:ro" \
    -v "$ROOT/wrap/logue:/tswrap:ro" \
    -h logue-sdk \
    "$CONTAINER_IMAGE" \
    /app/cmd_entry bash -c "
        source /app/drumlogue/environment && \
        cd /workspace/drumlogue/$UNIT && \
        make clean USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG} && \
        make USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG} && \
        make install USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG}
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
