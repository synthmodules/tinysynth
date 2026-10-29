#!/bin/bash
# Build a tinysynth module as an NTS-1 mkII oscillator unit.
#
# One source -- wrap/nts1mk2/unit.c plus modules/<module>/module.c, or the
# generated tree of an hvcc module -- becomes the package the NTS-1 mkII loads:
#
#   bin/<module>.nts1mkiiunit
#
# This is the third way a module reaches an instrument, beside the v1 packages
# (logue/build-v1.sh) and the armhf units drumlogue and microKORG2 take.  The
# device is a Cortex-M7, so the SDK's own nts-1_mkii Makefile and toolchain
# build it, in the same dev-env container as the v1 packages.
#
# The SDK checkout is mounted read-only at /sdk.  Inside the container its
# nts-1_mkii common/ and ld/ are copied into the image's writable /workspace,
# which is where the SDK's environment expects the platform to be, and the
# staged project is placed beside them: the SDK Makefile derives those two
# paths from the project's location, so the project has to sit inside the
# platform tree.  The environment itself writes a session backup under HOME
# (/workspace), which is why /workspace cannot be the read-only mount.
#
# Usage:
#   bash logue/build-nts1mk2.sh [module]
#   MODULE=pdwave bash logue/build-nts1mk2.sh
#   UNIT_ID=0x12345678 MODULE=pdwave bash logue/build-nts1mk2.sh
#
# UNIT_ID is the unit's id within the developer id.  It must differ between the
# units an instrument sees, or two modules share one slot, so it defaults to a
# CRC of the module name.  The developer id is the one the v1 units carry
# (wrap/logue/nts1mk2_unit.h; override with DEV_ID).
#
# The verdict is a manual run on the instrument.  What this script can say is
# that the unit is a Cortex-M7 shared object with its header in .unit_header,
# what it weighs, and whether anything expects a library the device will not
# resolve.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

MODULE="${1:-${MODULE:-tiny}}"
PROJECT="$MODULE"

LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

PROJECT_DIR="$SCRIPT_DIR/nts1mk2"
BUILD_DIR="$ROOT/build/nts1mk2/$MODULE"
STAGE_DIR="$BUILD_DIR/project"
OUT_DIR="$BUILD_DIR/out"
BIN_DIR="$ROOT/bin"

if [ ! -d "$PLATFORM_PATH/nts-1_mkii" ]; then
    echo "Error: NTS-1 mkII platform not found at $PLATFORM_PATH/nts-1_mkii" >&2
    echo "       Set LOGUE_SDK_PATH to your logue-sdk checkout." >&2
    exit 1
fi
if [ ! -f "$ROOT/modules/$MODULE/config.h" ]; then
    echo "Error: no module '$MODULE' in $ROOT/modules" >&2
    exit 1
fi
if [ -f "$ROOT/modules/$MODULE/hv_ids.h" ] && \
   ! ls "$ROOT/modules/$MODULE/hv/"*.cpp >/dev/null 2>&1; then
    echo "Error: module '$MODULE' is an hvcc module and modules/$MODULE/hv is missing." >&2
    echo "       generate it first: tools/hvcc-module.sh $MODULE <HeavyClassName>" >&2
    exit 1
fi

# A unit id was never assigned by a device, so deriving it from the module name
# keeps two builds from claiming the same slot.  cksum is POSIX and its CRC is
# 32-bit; a zero (unlikely) is not a useful id.
if [ -z "$UNIT_ID" ]; then
    CRC=$(printf '%s' "$MODULE" | cksum | cut -d' ' -f1)
    [ "$CRC" -ne 0 ] 2>/dev/null || CRC=1
    UNIT_ID=$(printf '0x%08x' "$CRC")
fi

# The container writes as its own uid (a subuid on the host), so /out is handed
# to it world-writable and cleared first: a package left from an earlier run
# would otherwise be reported as if this run had built it.
rm -rf "$BUILD_DIR"
mkdir -p "$STAGE_DIR" "$OUT_DIR" "$BIN_DIR"
chmod 777 "$OUT_DIR" 2>/dev/null || true
cp -f "$PROJECT_DIR/Makefile" "$PROJECT_DIR/config.mk" "$STAGE_DIR/"

echo "========================================"
echo "Building $MODULE for the NTS-1 mkII"
echo "========================================"
echo "Module:     $ROOT/modules/$MODULE"
echo "SDK:        $PLATFORM_PATH"
echo "Container:  $CONTAINER_IMAGE"
echo "Unit id:    $UNIT_ID (module name CRC unless UNIT_ID is given)"
echo "Output:     $BIN_DIR/$MODULE.nts1mkiiunit"
echo ""

podman run --rm \
    -v "$PLATFORM_PATH:/sdk:ro" \
    -v "$ROOT:/ts:ro" \
    -v "$STAGE_DIR:/proj:ro" \
    -v "$OUT_DIR:/out:rw" \
    -h logue-sdk \
    "$CONTAINER_IMAGE" \
    /app/cmd_entry bash -c '
        set -e
        source /app/nts-1_mkii/environment >/dev/null 2>&1

        MODULE="'"$MODULE"'"
        UNIT_ID="'"$UNIT_ID"'"
        mkflags="MODULE=$MODULE UNIT_ID=$UNIT_ID CMSISDIR=/sdk/ext/CMSIS/CMSIS"

        # The Makefile derives common/ and ld/ from the project directory, so
        # the platform is copied into the container writable /workspace and
        # the project placed inside it.  Nothing in the SDK checkout is written
        # to; the CMSIS headers are used from /sdk directly.
        rm -rf /workspace/nts-1_mkii
        mkdir -p /workspace/nts-1_mkii/project
        cp -r /sdk/nts-1_mkii/common /sdk/nts-1_mkii/ld /workspace/nts-1_mkii/
        cp /proj/Makefile /proj/config.mk /workspace/nts-1_mkii/project/
        cd /workspace/nts-1_mkii/project

        if ! make $mkflags >/tmp/build.log 2>&1; then
            echo "FAIL (build)"
            tail -40 /tmp/build.log
            exit 1
        fi
        # install is the SDK rule that copies the elf, strips it and names it
        # .nts1mkiiunit; the unstripped elf is kept for the size report.
        if ! make install $mkflags INSTALLDIR=/out >>/tmp/build.log 2>&1; then
            echo "FAIL (package)"
            tail -40 /tmp/build.log
            exit 1
        fi
        cp build/$MODULE.elf /out/$MODULE.elf

        grep -E "^(Done|text|[[:space:]]*[0-9]+)" /tmp/build.log | tail -3 || true
    '

# Hand the staged files back to the invoking user.  Inside the user namespace
# we are root, and root maps to the invoking host user, so the target is 0:0 --
# passing $(id -u):$(id -g) would name a subuid and leave them just as unusable.
podman unshare chown -R 0:0 "$BUILD_DIR" \
    || echo "Warning: could not reclaim ownership of $BUILD_DIR" >&2

UNIT="$OUT_DIR/$MODULE.nts1mkiiunit"
ELF="$OUT_DIR/$MODULE.elf"
if [ ! -f "$UNIT" ]; then
    echo "Error: the build produced no $MODULE.nts1mkiiunit" >&2
    exit 1
fi
cp -f "$UNIT" "$BIN_DIR/"

echo ""
echo "✓ bin/$MODULE.nts1mkiiunit"
ls -l "$BIN_DIR/$MODULE.nts1mkiiunit"

# What the package is, checked rather than assumed.
#
# readelf prints the section number in brackets and every value in hex; strip
# the brackets so the columns do not shift between one- and two-digit numbers,
# and convert the sizes the report quotes.
section() {
    readelf -SW "$1" | sed 's/^ *\[ *[0-9]*\]//' | awk -v s="$2" '$1==s{print $5}'
}
hexval() {
    [ -n "$1" ] && printf '%d' "$((16#$1))" || printf '?'
}

echo ""
echo "ELF"
echo "  $(file -b "$UNIT")"
if [ -f "$ELF" ]; then
    echo "  header: $(hexval "$(section "$ELF" .unit_header)") bytes (one unit_header_t plus the SDK's weak fallback)"
    NEEDED=$(readelf -d "$ELF" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p')
    if [ -n "$NEEDED" ]; then
        echo "  NEEDED: $(echo "$NEEDED" | tr '\n' ' ')"
    else
        echo "  NEEDED: none"
    fi
    UND=$(readelf --dyn-syms "$ELF" | awk '$7=="UND"{print $8}' | sort -u)
    if [ -n "$UND" ]; then
        echo "  undefined dynamic symbols: $(echo "$UND" | tr '\n' ' ')"
    else
        echo "  undefined dynamic symbols: none"
    fi
    echo "  sizes (unstripped): text $(hexval "$(section "$ELF" .text)")," \
         "data $(hexval "$(section "$ELF" .data)")," \
         "bss $(hexval "$(section "$ELF" .bss)") bytes"
fi
echo "  package: $(stat -c%s "$UNIT") bytes stripped"

echo ""
echo "Copy the package to the instrument with the NTS-1 mkII librarian or"
echo "logue-cli.  The first two parameters are the A and B knobs; the rest are"
echo "under the encoder with OSC held."
