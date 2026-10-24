/*
 * modules/tiny/config.h - the reference module.
 *
 * X(Name, min, max, center, init, type).  The wrappers and the loadable
 * module all read this file, so a parameter is declared once.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

#define TS_MODULE_NAME   "Tiny"
#define TS_MODULE_VOICES 8

#define TS_MODULE_PARAMS(X)                      \
    X(WAVE,    0,   3,   0,   0, TS_PTYPE_ENUM)  \
    X(CUTOFF,  0, 127,  64,  96, TS_PTYPE_NONE)  \
    X(RESON,   0, 127,   0,   0, TS_PTYPE_NONE)  \
    X(ATTACK,  0, 127,   0,   8, TS_PTYPE_NONE)  \
    X(DECAY,   0, 127,   0,  40, TS_PTYPE_NONE)  \
    X(SUSTAIN, 0, 127,   0, 100, TS_PTYPE_NONE)  \
    X(RELEASE, 0, 127,   0,  32, TS_PTYPE_NONE)  \
    X(DRIVE,   0, 127,   0,   0, TS_PTYPE_NONE)  \
    X(LEVEL,   0, 127,   0, 100, TS_PTYPE_NONE)

/* microKORG2 knobs read 0..1000 for the non-enum parameters. */
#define TS_MK2_SCALE_1000 1

/* Names for the WAVE enum values, for hosts that show them. */
#define TS_PARAM_STR(id, value) ts_tiny_param_str((id), (value))
static inline const char *ts_tiny_param_str(int32_t id, int32_t value) {
    static const char *const waves[4] = {"Saw", "Square", "Tri", "Sine"};
    return (id == 0 && value >= 0 && value < 4) ? waves[value] : 0;
}

/* The same words abbreviated, for a host whose readout must also carry the
 * knob's name ("WAV Sqr" in the device's eight-character column).  The
 * compiled units never ask for these: their header names the knob, so they
 * have the whole column for "Square". */
#define TS_PARAM_STR_SHORT(id, value) ts_tiny_param_str_short((id), (value))
static inline const char *ts_tiny_param_str_short(int32_t id, int32_t value) {
    static const char *const waves[4] = {"Saw", "Sqr", "Tri", "Sin"};
    return (id == 0 && value >= 0 && value < 4) ? waves[value] : 0;
}

#endif /* TS_MODULE_CONFIG_H */
