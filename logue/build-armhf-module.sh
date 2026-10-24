#!/usr/bin/env bash
#
# logue/build-armhf-module.sh - build module .synthmodule files for the
# drumlogue (armhf) with the logue SDK container.
#
#   bash logue/build-armhf-module.sh pdwave
#   bash logue/build-armhf-module.sh pdwave pdnote
#
# The artifact lands in build/<module>/armhf/<module>-armhf.synthmodule.  Copy
# it to the drumlogue's userfs Programs directory -- the flat userfs export,
# usually /var/lib/drumlogued/userfs/Programs/ -- beside the tshost.drmlgunit
# unit.  The name carries the architecture so an aarch64 build of the same
# module cannot replace it there; the loader would refuse such a file anyway,
# but a silent missing module is a worse answer than a name that says so.
#
# This is for hosts without arm-linux-gnueabihf-gcc/g++.  With a cross
# compiler installed, `make MODULE=pdwave armhf` is the shorter route; this
# script only supplies the SDK's compiler and the flags CROSS_COMPILE cannot
# express for a C++ module.
#
# MIT License.  Copyright (c) 2026 Gerard Braad.
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "usage: $0 <module> [module ...]" >&2
    echo "  e.g. $0 pdwave" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
LOGUE_SDK_PATH="${LOGUE_SDK_PATH:-$HOME/Projects/logue/logue-sdk}"
PLATFORM_PATH="$LOGUE_SDK_PATH/platform"
CONTAINER_IMAGE="${CONTAINER_IMAGE:-ghcr.io/gbraad-logue/logue-sdk/dev-env:latest}"

if [ ! -d "$PLATFORM_PATH/drumlogue" ]; then
    echo "Error: drumlogue platform not found at $PLATFORM_PATH/drumlogue" >&2
    echo "       Set LOGUE_SDK_PATH to your logue-sdk checkout." >&2
    exit 1
fi

for module in "$@"; do
    if [ ! -f "$ROOT/modules/$module/config.h" ]; then
        echo "Error: no module '$module' in modules/" >&2
        exit 1
    fi
done

echo "========================================"
echo "Building armhf modules: $*"
echo "========================================"
echo "Platform:    $PLATFORM_PATH"
echo "Container:   $CONTAINER_IMAGE"
echo ""

# The image's entrypoint switches to its own user; run as root so the build
# writes into this repository as the invoking user (rootless podman maps it).
podman run --rm --user 0 --entrypoint /bin/bash \
    -v "$ROOT:/ts:rw" \
    "$CONTAINER_IMAGE" \
    -c '
        source /app/drumlogue/environment >/dev/null
        cd /ts
        for m in "$@"; do
            echo "---- $m"
            make MODULE="$m" armhf \
                 ARMHF_CC=arm-unknown-linux-gnueabihf-gcc \
                 ARMHF_CXX=arm-unknown-linux-gnueabihf-g++
            # The loader reads .dynsym/.hash; .symtab and .debug_* are dead
            # weight on the instrument (about 16 KB for a small hvcc module).
            arm-unknown-linux-gnueabihf-strip --strip-unneeded \
                "build/$m/armhf/$m-armhf.synthmodule"
        done
    ' build-armhf-module "$@"

echo
for module in "$@"; do
    echo "wrote $ROOT/build/$module/armhf/$module-armhf.synthmodule"
done
echo
echo "Copy each .synthmodule to the drumlogue's userfs Programs directory,"
echo "e.g. /var/lib/drumlogued/userfs/Programs/, and rescan in tshost."
