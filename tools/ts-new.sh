#!/usr/bin/env bash
# ts-new.sh - scaffold a module from modules/template.
#
#   bash tools/ts-new.sh <name>
#
# <name> becomes the directory name and the displayed unit name; it must be
# lower-case letters, digits or underscore.  The microKORG2 ABI allows 8
# characters, so longer names can only be built for drumlogue.
#
# MIT License.  Copyright (c) 2026 Gerard Braad.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
name="${1:-}"

if [ -z "$name" ]; then
    echo "usage: bash tools/ts-new.sh <name>" >&2
    exit 1
fi
case "$name" in
    *[!a-z0-9_]*)
        echo "name must be lower-case letters, digits or _: $name" >&2
        exit 1
        ;;
esac
if [ "${#name}" -gt 13 ]; then
    echo "name is longer than 13 characters: $name" >&2
    exit 1
fi
if [ -e "$root/modules/$name" ]; then
    echo "modules/$name already exists" >&2
    exit 1
fi

mkdir -p "$root/modules/$name"
cp "$root/modules/template/config.h" "$root/modules/$name/config.h"
cp "$root/modules/template/module.c" "$root/modules/$name/module.c"

sed -i "s|modules/template/|modules/$name/|" \
    "$root/modules/$name/config.h" "$root/modules/$name/module.c"
sed -i "s/TS_MODULE_NAME   \"Template\"/TS_MODULE_NAME   \"$name\"/" \
    "$root/modules/$name/config.h"

echo "created modules/$name"
if [ "${#name}" -gt 8 ]; then
    echo "note: longer than 8 characters, so the microKORG2 wrapper will not build"
fi
echo "next: edit modules/$name/config.h and modules/$name/module.c"
echo "      make check MODULE=$name"
