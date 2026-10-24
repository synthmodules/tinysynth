#!/bin/bash
# Build a tinysynth module as a logue SDK v1 oscillator.
#
# One source -- wrap/v1/unit.c plus modules/<module>/module.c -- becomes the
# three packages the three v1 devices accept:
#
#   nutekt-digital  (NTS-1 mkI)   bin/<module>.ntkdigunit
#   prologue                      bin/<module>.prlgunit
#   minilogue-xd                  bin/<module>.mnlgxdunit
#
# There is no ".nts1unit": the NTS-1 mkI reads the nutekt-digital package.
#
# The three are one build of one source.  They differ in one byte -- the
# platform id in the 64-byte hook table, which comes from each platform
# directory's own inc/userprg.h (USER_TARGET_PLATFORM) -- and in the manifest's
# "platform" field, which is the one thing the build cannot derive and is
# rewritten here in the staged copy.  logue/v1/Makefile derives MCU_MODEL and
# the package extension from PLATFORMDIR for the same reason; see its header.
#
# The manifest is generated, never checked in: tools/v1-manifest.c expands the
# module's config.h (the same X-macro the wrapper and the compiled units read)
# into the JSON a v1 device wants.  Its parameter count comes from ts_v1.h, so
# it and the wrapper cannot disagree about how many knobs the module gets.
#
# The build runs in the logue-sdk dev-env container, the way rfx's
# build-rghakkuh.sh builds its v1 units: the v1 environments are
# /app/{nts-1,prologue,minilogue-xd} but the toolchain they name is not shipped
# in the image, so the system arm-none-eabi-gcc is used (GCC_BIN_PATH=/usr/bin).
#
# The SDK checkout is mounted read-only, this tree is mounted read-only at /ts,
# and the staged project (the Makefile, project.mk and the generated manifest)
# is copied inside the container, so neither the SDK nor the tree is written to.
#
# Usage:
#   bash logue/build-v1.sh [all|nts1|prologue|minilogue-xd]
#   MODULE=drums bash logue/build-v1.sh
#
# A second module built from the same dev_id needs its own prg_id; pass both:
#   DEV_ID=1920103542 PRG_ID=7 MODULE=drums bash logue/build-v1.sh
#
# The verdict is a manual run on the instrument.  What this script can say is
# that the three payloads are one build (they differ in byte 8 and nothing
# else), that each package's manifest names its device, and how much of the
# 32KB the linker script allows the unit took.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

MODULE="${MODULE:-tiny}"
PROJECT="$MODULE"

LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

PROJECT_DIR="$SCRIPT_DIR/v1"
BUILD_DIR="$ROOT/build/v1/$MODULE"
STAGE_DIR="$BUILD_DIR/project"
OUT_DIR="$BUILD_DIR/out"
BIN_DIR="$ROOT/bin"

WHICH="${1:-all}"
case "$WHICH" in
    all)           PLATS="nutekt-digital prologue minilogue-xd" ;;
    nts1|nts-1|nutekt-digital) PLATS="nutekt-digital" ;;
    prologue)      PLATS="prologue" ;;
    minilogue-xd|miniloguexd) PLATS="minilogue-xd" ;;
    *) echo "Usage: $0 [all|nts1|prologue|minilogue-xd]" >&2; exit 2 ;;
esac

if [ ! -d "$PLATFORM_PATH/nutekt-digital" ]; then
    echo "Error: SDK v1 platforms not found at $PLATFORM_PATH" >&2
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

mkdir -p "$BIN_DIR" "$STAGE_DIR" "$OUT_DIR"
# The container writes as its own uid, which rootless podman maps to a subuid
# on the host; files it creates are readable but not replaceable here.  It
# writes into $OUT_DIR of its own and the host copies the results out -- which
# only needs read -- and the whole stage is handed back at the end.
#
# $OUT_DIR is cleared first: a package left from an earlier run would otherwise
# be reported as if this run had built it, and the payload comparison below
# would compare a stale build.
rm -f "$OUT_DIR"/*.ntkdigunit "$OUT_DIR"/*.prlgunit "$OUT_DIR"/*.mnlgxdunit \
      "$OUT_DIR"/*.elf "$OUT_DIR"/*.payload.bin
chmod 777 "$OUT_DIR" 2>/dev/null || true

# The staged project is what the container copies into its own scratch
# directory: the Makefile, the project definition, and the manifest.  Nothing
# else is needed, and nothing here is the source -- that stays under /ts.
cp -f "$PROJECT_DIR/Makefile" "$PROJECT_DIR/project.mk" "$STAGE_DIR/"

if ! cc -O2 -std=c99 -Wall -Wextra \
        -I"$ROOT/include" -I"$ROOT/modules/$MODULE" -I"$ROOT/wrap/v1" \
        -o "$BUILD_DIR/v1-manifest" "$ROOT/tools/v1-manifest.c"; then
    echo "Error: could not build tools/v1-manifest.c" >&2
    exit 1
fi
if [ -n "$DEV_ID" ] && [ -n "$PRG_ID" ]; then
    "$BUILD_DIR/v1-manifest" "$DEV_ID" "$PRG_ID" > "$STAGE_DIR/manifest.json"
else
    "$BUILD_DIR/v1-manifest" > "$STAGE_DIR/manifest.json"
fi
if ! grep -q '"num_param"' "$STAGE_DIR/manifest.json"; then
    echo "Error: the generated manifest is not what v1-manifest.c printed" >&2
    exit 1
fi

echo "========================================"
echo "Building $MODULE for the logue SDK v1 platforms"
echo "========================================"
MANIFEST_NAME=$(sed -n 's/.*"name" : "\([^"]*\)".*/\1/p' "$STAGE_DIR/manifest.json")
MANIFEST_PARAMS=$(sed -n 's/.*"num_param" : \([0-9]*\).*/\1/p' "$STAGE_DIR/manifest.json")
echo "Module:    $ROOT/modules/$MODULE"
echo "SDK:       $PLATFORM_PATH"
echo "Container: $CONTAINER_IMAGE"
echo "Platforms: $PLATS"
echo "Manifest:  $MANIFEST_NAME, $MANIFEST_PARAMS parameters"
echo "Output:    $BIN_DIR"
echo ""

podman run --rm \
    -v "$PLATFORM_PATH:/sdk/platform:ro" \
    -v "$ROOT:/ts:ro" \
    -v "$STAGE_DIR:/proj:ro" \
    -v "$OUT_DIR:/out:rw" \
    -h logue-sdk \
    "$CONTAINER_IMAGE" \
    /app/cmd_entry bash -c '
        PLATS="'"$PLATS"'"
        PROJECT="'"$PROJECT"'"
        MODULE="'"$MODULE"'"
        rc=0
        for plat in $PLATS; do
            case $plat in
                nutekt-digital) env=nts-1 ;;
                *)              env=$plat ;;
            esac
            source /app/$env/environment >/dev/null 2>&1

            d=/tmp/b/$plat/$PROJECT
            rm -rf "$d"; mkdir -p "$(dirname "$d")"
            cp -r /proj "$d"

            # The manifest names the device and is the one field the build
            # cannot derive from the sources, so it is rewritten here.  A
            # stale one is accepted by nothing and is worth failing on, so it
            # is checked rather than assumed.
            sed -i "s|\"platform\" *: *\"[^\"]*\"|\"platform\" : \"$plat\"|" \
                "$d/manifest.json"
            if ! grep -q "\"platform\" : \"$plat\"" "$d/manifest.json"; then
                echo "FAIL  $plat (manifest platform)"; rc=1; continue
            fi

            mkflags="PLATFORMDIR=/sdk/platform/$plat
                     EXTDIR=/sdk/platform/ext
                     GCC_BIN_PATH=/usr/bin
                     MODULE=$MODULE
                     PROJECT=$PROJECT"

            cd "$d"
            # Two steps, the way the SDK v1 references are built: `all` is the
            # objects and the elf, and only `install` packages them -- a zip of
            # manifest.json and the raw payload.  install defaults to moving it
            # into PROJECTDIR, which is this staged copy, where it is picked up
            # from below.
            #
            # Nothing in this script may contain a single quote: the whole
            # container command is one single-quoted argument on the host side.
            if ! make $mkflags >/tmp/b/$plat.log 2>&1; then
                echo "FAIL  $plat (build)"
                tail -20 /tmp/b/$plat.log
                rc=1; continue
            fi
            if ! make install $mkflags >>/tmp/b/$plat.log 2>&1; then
                echo "FAIL  $plat (package)"
                tail -20 /tmp/b/$plat.log
                rc=1; continue
            fi

            case $plat in
                nutekt-digital) ext=ntkdigunit ;;
                prologue)       ext=prlgunit  ;;
                minilogue-xd)   ext=mnlgxdunit ;;
            esac
            pkg=$(ls *.$ext 2>/dev/null | head -1)
            [ -n "$pkg" ] || { echo "FAIL  $plat (no package)"; rc=1; continue; }

            # Remove before writing: on a re-run the target exists and belongs
            # to the invoking user, and this container uid cannot open it for
            # writing even with the directory open to it.  Unlinking needs
            # only the directory, and it also means a failed copy leaves no
            # stale file behind.  The elf and the payload are kept under the
            # package name -- all three builds produce $PROJECT.bin, so
            # keeping the project name would leave only the last platform.
            rm -f "/out/$pkg" "/out/$pkg.elf" "/out/$pkg.payload.bin"
            cp "$pkg" /out/ || { echo "FAIL  $plat (copy pkg)"; rc=1; continue; }
            cp build/*.elf /out/"$pkg.elf" 2>/dev/null \
                || echo "WARN  $plat (no elf)"
            cp build/*.bin /out/"$pkg.payload.bin" 2>/dev/null \
                || echo "WARN  $plat (no payload)"

            hdr=$(grep -o "\"platform\" *: *\"[^\"]*\"" "$d/manifest.json")
            echo "OK    $plat -> $pkg  ($(stat -c%s "$pkg") bytes, $hdr)"
            echo "      sizes: $(arm-none-eabi-size build/*.elf | tail -1)"
            echo "      payload: $(stat -c%s build/*.bin) bytes of the 32768 the linker script allows"
            cd /
        done
        exit $rc
    '

# Hand the staged files back to the invoking user.  Inside the user namespace
# we are root, and root maps to the invoking host user, so the target is 0:0 --
# passing $(id -u):$(id -g) would name a subuid and leave them just as unusable.
podman unshare chown -R 0:0 "$BUILD_DIR" \
    || echo "Warning: could not reclaim ownership of $BUILD_DIR" >&2

echo ""
for pkg in "$OUT_DIR"/*.ntkdigunit "$OUT_DIR"/*.prlgunit "$OUT_DIR"/*.mnlgxdunit; do
    [ -f "$pkg" ] || continue
    cp -f "$pkg" "$BIN_DIR/"
    echo "  $BIN_DIR/$(basename "$pkg")"
done

# What the three packages are, checked rather than assumed: one build of one
# source differs in the platform id (payload byte 8, zero-based) and in
# nothing else.  A second differing byte means something in the build is
# per-platform that should not be.
ntk="$OUT_DIR/$MODULE.ntkdigunit.payload.bin"
if [ -f "$ntk" ]; then
    echo ""
    echo "Payloads (byte 8 is the hook table's platform id)"
    for p in "$OUT_DIR/$MODULE".*unit.payload.bin; do
        [ -f "$p" ] || continue
        echo "  $(basename "$p"): $(stat -c%s "$p") bytes, platform byte 8 = $(od -An -tu1 -j8 -N1 "$p" | tr -d ' ')"
    done
    for p in "$OUT_DIR/$MODULE".prlgunit.payload.bin \
             "$OUT_DIR/$MODULE".mnlgxdunit.payload.bin; do
        [ -f "$p" ] || continue
        diff=$(cmp -l "$ntk" "$p" | wc -l)
        if [ "$diff" -eq 1 ]; then
            echo "  $(basename "$p"): one byte differs from the nutekt-digital payload"
        else
            echo "  $(basename "$p"): $diff bytes differ from the nutekt-digital payload" >&2
            exit 1
        fi
    done
fi

echo ""
echo "The board is the verdict: copy a package to the instrument and load it."
