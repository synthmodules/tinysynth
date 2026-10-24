/*
 * modules/drums/config.h - a two-instrument drum module.
 *
 * A module's parameter list is its own: nothing in the ABI, the wrappers or
 * the test runner knows these names.  X(Name, min, max, center, init, type)
 * is expanded into TS_P_* identifiers, the ts_param_t table, and the
 * drumlogue / microKORG2 headers.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

#define TS_MODULE_NAME   "Drums"
#define TS_MODULE_VOICES 8

/* Names fit the microKORG2's 8-character limit -- and, because the name here
 * is also the string the compiled units put in unit_header, they must use only
 * the characters a logue device accepts.  The drumlogue's list is
 * " ABC...Z abc...z 0-9 !?#$%&'()*+,-.:;<=>@" (platform/drumlogue/README.md),
 * which has NO underscore: a `K_TUNE` is drawn as "K" on the device, the
 * panel stopping at the first character it does not accept.  Hence KTUNE. */
#define TS_MODULE_PARAMS(X)                          \
    X(KTUNE,  0, 127, 64,  40, TS_PTYPE_NONE)        \
    X(KDECAY, 0, 127,  0,  55, TS_PTYPE_NONE)        \
    X(KTONE,  0, 127,  0,  40, TS_PTYPE_NONE)        \
    X(KLEVEL, 0, 127,  0, 100, TS_PTYPE_NONE)        \
    X(STUNE,  0, 127, 64,  60, TS_PTYPE_NONE)        \
    X(SDECAY, 0, 127,  0,  45, TS_PTYPE_NONE)        \
    X(STONE,  0, 127,  0,  70, TS_PTYPE_NONE)        \
    X(SLEVEL, 0, 127,  0,  90, TS_PTYPE_NONE)

/* microKORG2 knobs read 0..1000 for the non-enum parameters. */
#define TS_MK2_SCALE_1000 1

/* The generic checks play this note.  GM bass drum 1, which this module maps. */
#define TS_MODULE_TEST_NOTE 36

#endif /* TS_MODULE_CONFIG_H */
