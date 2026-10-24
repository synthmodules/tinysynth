#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Build WAMR's fast interpreter as libvmlib.a for the drumlogue, with the logue
# SDK's cross compiler and without cmake.
#
# This script runs *inside* the logue SDK dev-env container; build-drumlogue.sh
# mounts the WAMR tree read-only at WAMR_ROOT and a writable directory at
# WAMR_OUT, then calls it.  The source list is the set WAMR's own CMake build
# compiles for "interpreter + libc-builtin, no WASI, no AOT/JIT", matching the
# host build that tinysynth's tshost_wasm uses.
set -e

WAMR_ROOT="${WAMR_ROOT:-/wamr}"
WAMR_OUT="${WAMR_OUT:-/wamr-build}"
CC="${CROSS_COMPILE}gcc"
AR="${CROSS_COMPILE}ar"
RANLIB="${CROSS_COMPILE}ranlib"

if [ ! -d "$WAMR_ROOT/core/iwasm" ]; then
    echo "build-wamr-arm: no WAMR tree at $WAMR_ROOT" >&2
    exit 1
fi

OBJ="$WAMR_OUT/obj"
rm -rf "$OBJ"
mkdir -p "$OBJ" "$WAMR_OUT"

DEFS="-DBUILD_TARGET_ARM -DBUILD_TARGET=\"ARMV7\""
DEFS="$DEFS -DBH_PLATFORM_LINUX -DBH_MALLOC=wasm_runtime_malloc"
DEFS="$DEFS -DBH_FREE=wasm_runtime_free"
DEFS="$DEFS -DWASM_ENABLE_INTERP=1 -DWASM_ENABLE_FAST_INTERP=1"
DEFS="$DEFS -DWASM_ENABLE_LIBC_BUILTIN=1"
DEFS="$DEFS -DWASM_ENABLE_MULTI_MODULE=0 -DWASM_ENABLE_SHARED_MEMORY=0"
DEFS="$DEFS -DWASM_ENABLE_BULK_MEMORY=1 -DWASM_ENABLE_BULK_MEMORY_OPT=1"
DEFS="$DEFS -DWASM_ENABLE_CALL_INDIRECT_OVERLONG=0"
DEFS="$DEFS -DWASM_ENABLE_MINI_LOADER=0 -DWASM_ENABLE_EXTENDED_CONST_EXPR=0"
DEFS="$DEFS -DWASM_ENABLE_AOT_INTRINSICS=0 -DWASM_ENABLE_QUICK_AOT_ENTRY=0"
DEFS="$DEFS -DWASM_ENABLE_SHRUNK_MEMORY=1"
DEFS="$DEFS -DWASM_GLOBAL_HEAP_SIZE=10485760"
DEFS="$DEFS -DWASM_HAVE_MREMAP=1"
# A unit is a plugin in the drumlogue's audio daemon.  Software bounds checks
# avoid installing the SIGSEGV handler WAMR's hardware check needs.
DEFS="$DEFS -DWASM_DISABLE_HW_BOUND_CHECK=1"
DEFS="$DEFS -DWASM_DISABLE_STACK_HW_BOUND_CHECK=1"
DEFS="$DEFS -DWASM_DISABLE_WAKEUP_BLOCKING_OP=1"
DEFS="$DEFS -DWASM_DISABLE_WRITE_GS_BASE=1 -D_GNU_SOURCE"

INC="-I$WAMR_ROOT/core/iwasm/include"
INC="$INC -I$WAMR_ROOT/core/shared/platform/include"
INC="$INC -I$WAMR_ROOT/core/shared/platform/linux"
INC="$INC -I$WAMR_ROOT/core/shared/platform/common/posix"
INC="$INC -I$WAMR_ROOT/core/shared/mem-alloc"
INC="$INC -I$WAMR_ROOT/core/iwasm/common"
INC="$INC -I$WAMR_ROOT/core/shared/utils"
INC="$INC -I$WAMR_ROOT/core/iwasm/interpreter"
INC="$INC -I$WAMR_ROOT/core/iwasm/libraries/libc-builtin"

FLAGS="-march=armv7-a -mtune=cortex-a7 -marm -mfloat-abi=hard -mfpu=neon-vfpv4"
# -O2, not -Os: the interpreter is the device's only execution mode for a
# portable module (WAMR has no ARM JIT and an AOT build would not be portable),
# and it shares the audio thread's 1 ms SCHED_DEADLINE runtime with the rest of
# the daemon.  Size is not the constraint here; the deadline is.
FLAGS="$FLAGS -std=gnu99 -O2 -ffunction-sections -fdata-sections"
FLAGS="$FLAGS -fno-strict-aliasing -fomit-frame-pointer -fPIC"
FLAGS="$FLAGS -fvisibility=hidden -DWASM_RUNTIME_API_EXTERN="
FLAGS="$FLAGS -Wno-unused -Wno-unused-parameter"

SRCS="$WAMR_ROOT/core/shared/platform/linux/platform_init.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_blocking_op.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_malloc.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_memmap.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_sleep.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_thread.c"
SRCS="$SRCS $WAMR_ROOT/core/shared/platform/common/posix/posix_time.c"
SRCS="$SRCS $(ls "$WAMR_ROOT"/core/shared/mem-alloc/ems/*.c)"
SRCS="$SRCS $WAMR_ROOT/core/shared/mem-alloc/mem_alloc.c"
SRCS="$SRCS $(ls "$WAMR_ROOT"/core/shared/utils/*.c)"
SRCS="$SRCS $(ls "$WAMR_ROOT"/core/iwasm/libraries/libc-builtin/*.c)"
SRCS="$SRCS $(ls "$WAMR_ROOT"/core/iwasm/common/*.c)"
SRCS="$SRCS $WAMR_ROOT/core/iwasm/common/arch/invokeNative_general.c"
SRCS="$SRCS $WAMR_ROOT/core/iwasm/interpreter/wasm_loader.c"
SRCS="$SRCS $WAMR_ROOT/core/iwasm/interpreter/wasm_runtime.c"
SRCS="$SRCS $WAMR_ROOT/core/iwasm/interpreter/wasm_interp_fast.c"

echo "build-wamr-arm: $($CC --version | head -1)"
for s in $SRCS; do
    $CC $FLAGS $DEFS $INC -c -o "$OBJ/$(basename "$s" .c).o" "$s"
done

rm -f "$WAMR_OUT/libvmlib.a"
$AR rcs "$WAMR_OUT/libvmlib.a" "$OBJ"/*.o
$RANLIB "$WAMR_OUT/libvmlib.a"
echo "build-wamr-arm: $(ls -l "$WAMR_OUT/libvmlib.a" | awk '{print $5}') bytes"
