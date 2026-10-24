/*
 * ts_hv_prelude.h - force-included before every hvcc translation unit.
 *
 * The generated Heavy code picks its SIMD width and its allocator from
 * compiler macros.  A tinysynth module is built for several devices with one
 * set of flags, so it takes the scalar path: one sample per step, no alignment
 * contract on the float buffer, and no NEON/SSE intrinsics.  A patch that
 * needs more speed can be built with the device's SIMD later, but then every
 * caller has to honour Heavy's block-size rules.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_HV_PRELUDE_H
#define TS_HV_PRELUDE_H

#ifndef HV_SIMD_NONE
#define HV_SIMD_NONE 1
#endif
#ifndef HV_SIMD_NEON
#define HV_SIMD_NEON 0
#endif
#ifndef HV_SIMD_SSE
#define HV_SIMD_SSE 0
#endif
#ifndef HV_SIMD_AVX
#define HV_SIMD_AVX 0
#endif
#ifndef HV_SIMD_FMA
#define HV_SIMD_FMA 0
#endif

/* Heavy's own platform probe has no bare-metal branch on a cross toolchain. */
#ifndef HV_BARE_METAL
#define HV_BARE_METAL 1
#endif

/* hv_assert() is compiled out; an assertion failure has nowhere to go. */
#ifndef NDEBUG
#define NDEBUG 1
#endif

#endif /* TS_HV_PRELUDE_H */
