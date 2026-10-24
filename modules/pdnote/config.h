/*
 * modules/pdnote/config.h - an hvcc module whose patch listens to notein.
 *
 * There is no ts_freq receiver here: hv_ids.h maps the ABI's note events to
 * hvcc's __hv_notein receiver, and the patch takes pitch and velocity from
 * that stream.  The shim still supplies the voice lifecycle and the envelope.
 *
 * Name, min, max, center, init, type.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

#define TS_MODULE_NAME   "Pdnote"
#define TS_MODULE_VOICES 1

#define TS_MODULE_PARAMS(X)                       \
    X(CUTOFF, 0, 127,  80,  80, TS_PTYPE_NONE)    \
    X(LEVEL,  0, 127,   0, 100, TS_PTYPE_NONE)

#define TS_MK2_SCALE_1000 1

#endif /* TS_MODULE_CONFIG_H */
