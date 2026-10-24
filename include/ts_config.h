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
 * identifier used for TS_P_Name; it is also the displayed name, spelled
 * verbatim into the compiled units' unit_header.  So it must be a name a
 * logue device accepts: the drumlogue's set is " ABC...Z abc...z 0-9
 * !?#$%&'()*+,-.:;<=>@" (platform/drumlogue/README.md) and has no
 * underscore -- a Name of K_TUNE is drawn as "K" on the instrument.  Use
 * KTUNE.  make strcheck checks every name against that set.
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

/* A second, abbreviated spelling of a value, for a host that must fit the
 * parameter's name in the same string.  Optional: without it a host asks for
 * the long form alone and drops the name to make room.  TS_PARAM_STR's answer
 * is still what the compiled units show. */
#ifndef TS_PARAM_STR_SHORT
#define TS_PARAM_STR_SHORT(id, value) ((void)(id), (void)(value), (const char *)0)
#endif

/* Freestanding modules have no strlen. */
static inline int ts_str_fits(const char *s, uint8_t width) {
    while (width != 0u && *s) {
        s++;
        width--;
    }
    return *s == '\0';
}

/* The module's words for a value, published through ts_module_t.param_str.
 *
 * A compiled unit gets these at build time: the wrapper calls TS_PARAM_STR
 * with the id it was compiled for.  A host unit loads the module after its own
 * header was written and cannot know the list, so it asks the module -- and
 * this is that hook, expanded from the same TS_PARAM_STR the compiled units
 * use, so both show the same word for the same value rather than two spellings
 * of it.  `width` is the room the caller has: the long form when it fits, the
 * short one when only that does, NULL when neither. */
static inline const char *ts_param_value_str(uint8_t id, int32_t value,
                                             uint8_t width) {
    const char *long_form = TS_PARAM_STR(id, value);
    const char *short_form = TS_PARAM_STR_SHORT(id, value);

    if (!long_form) return (const char *)0;
    if (width == 0u || ts_str_fits(long_form, width)) return long_form;
    if (short_form && ts_str_fits(short_form, width)) return short_form;
    return (const char *)0;
}

/* A drum module maps notes, so the generic checks must play one it responds
 * to.  Override in config.h. */
#ifndef TS_MODULE_TEST_NOTE
#define TS_MODULE_TEST_NOTE 60
#endif

typedef char ts_param_count_check[
    (TS_PARAM_COUNT <= (int)TS_MAX_PARAMS) ? 1 : -1];
/* 0 is valid for an effect module (no voices). A synth module with no
 * voices fails the generic checks. */
typedef char ts_voice_count_check[
    (TS_MODULE_VOICES >= 0 && TS_MODULE_VOICES <= (int)TS_MAX_VOICES) ? 1 : -1];
typedef char ts_module_name_check[(sizeof(TS_MODULE_NAME) > 1) ? 1 : -1];

#define TS_RANGE_ONE(name, min, max, ...) \
    typedef char ts_range_##name[((max) > (min)) ? 1 : -1];
TS_MODULE_PARAMS(TS_RANGE_ONE)

#endif /* TS_CONFIG_H */
