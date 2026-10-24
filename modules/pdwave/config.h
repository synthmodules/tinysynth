/*
 * modules/pdwave/config.h - knobs the Pure Data patch exposes.
 *
 * pdwave is an hvcc module: patch.pd is the source, hv/ is what hvcc made of
 * it, and wrap/hvcc/ts_hv_module.c adapts the generated context to
 * ts_module_t.  The parameter list must stay in the same order as
 * TS_HV_PARAM_RXS in hv_ids.h.
 *
 * Name, min, max, center, init, type.  The patch takes note pitch from the
 * shim's ts_freq receiver (Hz); TUNE scales it by 0.3..1.57, so the knobs can
 * stay the small integers every target's host expects.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

#define TS_MODULE_NAME   "Pdwave"
#define TS_MODULE_VOICES 1

#define TS_MODULE_PARAMS(X)                       \
    X(TUNE,   0, 127,  64,  64, TS_PTYPE_NONE)    \
    X(CUTOFF, 0, 127,  64,  96, TS_PTYPE_NONE)    \
    X(LEVEL,  0, 127,   0, 100, TS_PTYPE_NONE)

#define TS_MK2_SCALE_1000 1

#endif /* TS_MODULE_CONFIG_H */
