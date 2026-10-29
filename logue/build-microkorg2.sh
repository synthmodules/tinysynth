#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build the tinysynth host unit for the microKORG2 with the logue SDK
# container.
#
#   bash logue/build-microkorg2.sh
#   LOGUE_SDK_PATH=/path/to/logue-sdk bash logue/build-microkorg2.sh
#   DEBUG=1 bash logue/build-microkorg2.sh       the SDK's -Og -ggdb3 build
#
# Same layout as build-drumlogue.sh: one unit directory plus the shared engine
# mounted read-only at /tshost, tinysynth's headers at /tsinc, and the platform
# ABI copies at /tswrap.  The Makefile is the SDK's dummy-osc one, copied in on
# the first build.
#
# The artifact lands in bin/tshost.mk2unit.  Install it on the microKORG2 with
# logue-cli or the Editor, and put the .synthmodule files in /Programs on the
# device (that is /var/lib/microkorgd/userfs/Programs).
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

UNIT=tshost_microkorg2
UNIT_DIR="$SCRIPT_DIR/$UNIT"
ARTIFACT="$UNIT_DIR/tshost.mk2unit"

if [ ! -d "$PLATFORM_PATH/microkorg2" ]; then
    echo "Error: microKORG2 platform not found at $PLATFORM_PATH/microkorg2" >&2
    echo "       Set LOGUE_SDK_PATH to your logue-sdk checkout." >&2
    exit 1
fi

[ -f "$UNIT_DIR/Makefile" ] ||
    cp "$PLATFORM_PATH/microkorg2/dummy-osc/Makefile" "$UNIT_DIR/Makefile"

mkdir -p "$ROOT/bin"

# See build-drumlogue.sh: the SDK's post-link hook chowns build/ and .dep/ to
# the uid it reads off this directory, and USER_ID/GROUP_ID keep that to a
# chown the container's user may make.
chmod 777 "$UNIT_DIR" 2>/dev/null || true

echo "========================================"
echo "Building $UNIT for the microKORG2"
echo "========================================"
echo "Platform:    $PLATFORM_PATH"
echo "Container:   $CONTAINER_IMAGE"
echo ""

podman run --rm \
    -v "$PLATFORM_PATH:/workspace:rw" \
    -v "$UNIT_DIR:/workspace/microkorg2/$UNIT:rw" \
    -v "$SCRIPT_DIR/host:/tshost:ro" \
    -v "$ROOT/include:/tsinc:ro" \
    -v "$ROOT/wrap/logue:/tswrap:ro" \
    -h logue-sdk \
    "$CONTAINER_IMAGE" \
    /app/cmd_entry bash -c "
        source /app/microkorg2/environment && \
        cd /workspace/microkorg2/$UNIT && \
        make clean USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG} && \
        make USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG} && \
        make install USER_ID=user GROUP_ID=user HOST_PATH=/tshost \
             TS_INCLUDE=/tsinc TS_WRAP=/tswrap ${DEBUG:+DEBUG=$DEBUG}
    "

cp "$ARTIFACT" "$ROOT/bin/"

echo ""
echo "✓ bin/tshost.mk2unit"
ls -l "$ROOT/bin/tshost.mk2unit"
echo ""
echo "Install the unit on the microKORG2 with logue-cli or the Editor, and copy"
echo "the .synthmodule files you want it to host to /Programs on the device."
echo "The UNIT knob then lists them by the name each module gives itself."
