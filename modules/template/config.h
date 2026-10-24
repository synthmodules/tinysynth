/*
 * modules/template/config.h - module configuration.
 *
 * Everything a module declares lives here: its name, voice count, parameter
 * list and (optionally) its microKORG2 scaling and enum strings.  The loadable
 * module and both platform wrappers are generated from this one file.
 *
 * X(Name, min, max, center, init, type)
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_CONFIG_H
#define TS_MODULE_CONFIG_H

#include "tinysynth.h"

/* 13 characters on drumlogue, 8 on microKORG2. */
#define TS_MODULE_NAME   "Template"

/* 1..8. */
#define TS_MODULE_VOICES 4

/* At most 9 parameters; each name fits the smaller platform (8 chars). */
#define TS_MODULE_PARAMS(X)                      \
    X(WAVE,  0,   3, 0,   0, TS_PTYPE_ENUM)      \
    X(LEVEL, 0, 127, 0, 100, TS_PTYPE_NONE)

/* 1 = publish non-enum parameters on the microKORG2 0..1000 knob scale. */
#define TS_MK2_SCALE_1000 0

/* Optional: display strings for enum values.
#define TS_PARAM_STR(id, value) my_module_param_str((id), (value))
*/

#endif /* TS_MODULE_CONFIG_H */
