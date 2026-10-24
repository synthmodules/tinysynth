#!/usr/bin/env bash
# Build TSPico for one board with one embedded module.
#
#   bash pico/build.sh rp2040 tiny
#   bash pico/build.sh rp2350 drums
#
# Needs PICO_SDK_PATH, PICO_EXTRAS_PATH and PICO_PIO_USB_PATH, as for any
# Pico SDK project. Output: pico/build-<board>-<module>/tspico.elf and .uf2.
set -euo pipefail

board="${1:?usage: build.sh <rp2040|rp2350> <module> [build-dir]}"
module="${2:?usage: build.sh <rp2040|rp2350> <module> [build-dir]}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "${here}/.." && pwd)"
build="${3:-${here}/build-${board}-${module}}"

make -C "${root}" pico MODULE="${module}"

cmake -S "${here}" -B "${build}" -G Ninja \
    -DPICO_BOARD="waveshare_${board}_pizero" \
    -DTS_MODULE_FILE="${root}/build/${module}/pico/${module}-pico.synthmodule"
cmake --build "${build}"
