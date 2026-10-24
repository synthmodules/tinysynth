/*
 * ts_readout.h - the strings the logue wrappers return for a parameter.
 *
 * The drumlogue and microKORG2 panels draw the string a unit returns from
 * unit_get_param_str_value(), and that string replaces the **value**; the
 * parameter's name is drawn from the unit_header row the string belongs to.
 * The two shapes below exist because a unit is either of two things:
 *
 *   - ts_value_str(): a compiled unit, whose header was generated from the
 *     module's config.h.  The header already names the knob, so the string is
 *     the value alone -- "64", "Saw".  Prefixing the name here printed it
 *     twice, once by the panel from the header and once by us, and spent the
 *     narrow value column on a word that is already on screen.
 *
 *   - ts_readout(): a host unit, whose header can only say "P 1" because the
 *     hosted module is not known until it is loaded.  There the name has to
 *     travel in the string -- "CUT 64" -- the way rgkphost and rgntsynth's
 *     slot readouts do.  See ts_host_slot_readout() for the width budget.
 *
 * Freestanding: no libc, so no snprintf.  A module's TS_PARAM_STR() may supply
 * the value's words; otherwise it is written in decimal.
 *
 * Each parameter id gets its own buffer, because a panel gathers every
 * parameter's text before it draws any of them.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_READOUT_H
#define TS_READOUT_H

#include <stdint.h>

/* 12-character drumlogue name + space + a short word or number + NUL. */
#define TS_READOUT_LEN 32

/* Decimal into out[0..len), returns the count written.  `% 10` by a constant
 * is a multiply, not the libgcc division helper a freestanding unit cannot
 * link. */
static inline uint32_t ts_put_dec(char *out, uint32_t len, int32_t value) {
    char     tmp[12];
    uint32_t n = 0, i = 0, v;

    if (value < 0) {
        if (i < len) out[i++] = '-';
        v = (uint32_t)(-(value + 1)) + 1u;   /* INT32_MIN-safe */
    } else {
        v = (uint32_t)value;
    }
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (n != 0u && i < len) out[i++] = tmp[--n];
    return i;
}

/* Write just the value into out and return it: for a compiled unit, whose
 * header row already carries the parameter's name. */
static inline const char *ts_value_str(char *out, uint32_t len, int32_t value,
                                       const char *value_text) {
    uint32_t n = 0;

    if (!out || len == 0u) return out;
    len -= 1u;
    if (value_text && value_text[0]) {
        while (*value_text && n < len) out[n++] = *value_text++;
    } else {
        n += ts_put_dec(out + n, len - n, value);
    }
    out[n] = '\0';
    return out;
}

/* Write "<name> <value>" into out and return it.  A non-empty value_text is
 * the unit's own spelling of the value and replaces the number. */
static inline const char *ts_readout(char *out, uint32_t len,
                                     const char *name, int32_t value,
                                     const char *value_text) {
    uint32_t n = 0;

    if (!out || len == 0u) return out;
    len -= 1u;                              /* keep room for the terminator */
    while (name && *name && n < len) out[n++] = *name++;
    if (n != 0u && n < len) out[n++] = ' ';
    if (value_text && value_text[0]) {
        while (*value_text && n < len) out[n++] = *value_text++;
    } else {
        n += ts_put_dec(out + n, len - n, value);
    }
    out[n] = '\0';
    return out;
}

#endif /* TS_READOUT_H */
