/*
 * ts_config.h - expand a module's config.h into C declarations.
 *
 * A module directory has a config.h defining:
 *
 *   TS_MODULE_NAME    a string
 *   TS_MODULE_VOICES  how many voices it exposes
 *   TS_MODULE_PARAMS(X)
 *
 * and each X is X(Name, min, max, center, init, type).  Name is the
 * identifier used for TS_P_Name; it is also the displayed name.
 *
 * Optional:
 *   TS_MK2_SCALE_1000  publish non-enum parameters as 0..1000 on microKORG2
 *   TS_PARAM_STR(id, value)  the value's words ("Saw") in the panel readout;
 *                            the wrapper prefixes the parameter's name
 *   TS_MODULE_TEST_NOTE  note the generic checks play (default 60)
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_CONFIG_H
#define TS_CONFIG_H

#include "tinysynth.h"

#define TS_COUNT_ONE(...) + 1
#define TS_PARAM_COUNT (0 TS_MODULE_PARAMS(TS_COUNT_ONE))

#define TS_ENUM_ONE(name, ...) TS_P_##name,
enum { TS_MODULE_PARAMS(TS_ENUM_ONE) TS_P_COUNT };

#define TS_ROW_ONE(name, min, max, center, init, type) \
    { (int16_t)(min), (int16_t)(max), (int16_t)(center), (int16_t)(init), \
      (uint8_t)(type), 0, #name },

#ifndef TS_MK2_SCALE_1000
#define TS_MK2_SCALE_1000 0
#endif

#ifndef TS_PARAM_STR
#define TS_PARAM_STR(id, value) ((void)(id), (void)(value), (const char *)0)
#endif

/* A drum module maps notes, so the generic checks must play one it responds
 * to.  Override in config.h. */
#ifndef TS_MODULE_TEST_NOTE
#define TS_MODULE_TEST_NOTE 60
#endif

typedef char ts_param_count_check[
    (TS_PARAM_COUNT <= (int)TS_MAX_PARAMS) ? 1 : -1];
typedef char ts_voice_count_check[
    (TS_MODULE_VOICES >= 1 && TS_MODULE_VOICES <= (int)TS_MAX_VOICES) ? 1 : -1];
typedef char ts_module_name_check[(sizeof(TS_MODULE_NAME) > 1) ? 1 : -1];

#define TS_RANGE_ONE(name, min, max, ...) \
    typedef char ts_range_##name[((max) > (min)) ? 1 : -1];
TS_MODULE_PARAMS(TS_RANGE_ONE)

#endif /* TS_CONFIG_H */
