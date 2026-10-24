/*
 * ts_readout.h - "NAME value" strings for the logue wrappers.
 *
 * The drumlogue and microKORG2 panels draw the string a unit returns from
 * unit_get_param_str_value(), and that string replaces the number they would
 * have formatted themselves.  Returning the value alone loses which parameter
 * it belongs to as soon as the panel shows one knob at a time -- a hosted
 * effect's FX slot has exactly this problem, and rgkphost answers it with
 * "PAT 2" rather than "2".  These wrappers do the same with the module's own
 * parameter names: "CUTOFF 64", "WAVE Saw".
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
