#!/usr/bin/env bash
#
# tools/hvcc-module.sh - regenerate modules/<name>/hv from patch.pd.
#
#   tools/hvcc-module.sh pdwave Pdwave
#
# The second argument is the class name hvcc generates (and that hv_ids.h's
# TS_HV_NEW names).  It must be a C identifier and should be stable: the
# receiver hashes depend on the receiver names, not on it, but the generated
# header and constructor names do.
#
# hvcc is a Python package:  pip install hvcc  (or set HVCC=/path/to/hvcc).
#
# MIT License.  Copyright (c) 2026 Gerard Braad.

set -euo pipefail

if [ $# -lt 2 ]; then
    echo "usage: $0 <module-name> <HeavyClassName>" >&2
    echo "  e.g. $0 pdwave Pdwave" >&2
    exit 1
fi

module=$1
heavy=$2
root=$(cd "$(dirname "$0")/.." && pwd)
patch=$root/modules/$module/patch.pd
out=$root/modules/$module/hv
hvcc=${HVCC:-hvcc}

if [ ! -f "$patch" ]; then
    echo "no patch: $patch" >&2
    exit 1
fi
if ! command -v "$hvcc" >/dev/null 2>&1; then
    echo "hvcc not found; pip install hvcc or set HVCC=/path/to/hvcc" >&2
    exit 1
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$hvcc" "$patch" -n "$heavy" -o "$tmp" -g c

rm -rf "$out"
mkdir -p "$out"
cp "$tmp"/c/* "$out"/

echo "wrote $out"
echo
echo "receivers in hv/Heavy_$heavy.h:"
grep -E 'PARAM_IN_[A-Za-z0-9_]+ = 0x' "$out/Heavy_$heavy.h" |
    sed 's/^[[:space:]]*/  /' || true
echo
echo "plain receivers (no PARAM_IN constant), from the dispatch switch:"
param_re=$(sed -nE 's/.*PARAM_IN_([A-Za-z0-9_]+) = 0x.*/\1/p' "$out/Heavy_$heavy.h" |
    paste -sd'|' - || true)
plain=$(grep -E 'case 0x[0-9A-Fa-f]+: \{ // ' "$out/Heavy_$heavy.cpp" |
    sed -E 's/^[[:space:]]*case (0x[0-9A-Fa-f]+): \{ \/\/ (.*)$/  \2 = \1,/' |
    grep -v '^  __hv_' || true)
if [ -n "$plain" ]; then
    if [ -n "$param_re" ]; then
        printf '%s\n' "$plain" | grep -Eiv "^  ($param_re) = " || true
    else
        printf '%s\n' "$plain"
    fi
fi
echo
echo "internal receivers (notein and friends):"
grep -E 'case 0x[0-9A-Fa-f]+: \{ // __hv_' "$out/Heavy_$heavy.cpp" |
    sed -E 's/^[[:space:]]*case (0x[0-9A-Fa-f]+): \{ \/\/ (.*)$/  \2 = \1,/' || true
echo
echo "Now update hv_ids.h: TS_HV_NEW, TS_HV_PARAM_RXS (in config.h order),"
echo "and any TS_HV_RX_TS_* the shim should drive (notein uses __hv_notein)."
