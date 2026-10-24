/*
 * modules/drive/config.h - reference effect module.
 *
 * An effect module has an audio input: in_channels/out_channels and
 * render_fx(). It has no voices. Notes belong to the synth module before it.
 *
 * X(Name, min, max, center, init, type).
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

#define TS_MODULE_NAME   "Drive"
#define TS_MODULE_VOICES 0

#define TS_MODULE_PARAMS(X)                      \
    X(DRIVE, 0, 127,   0,  40, TS_PTYPE_NONE)    \
    X(TONE,  0, 127,  64,  96, TS_PTYPE_NONE)    \
    X(MIX,   0, 127,   0, 127, TS_PTYPE_DRYWET)

#endif /* TS_MODULE_CONFIG_H */
