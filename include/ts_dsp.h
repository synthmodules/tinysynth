/*
 * ts_dsp.h - small integer DSP helpers for tinysynth modules.
 *
 * Header-only and freestanding: no libc, no float, no allocation.  A module
 * may ignore this file and write its own DSP; nothing in the ABI depends on it.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_DSP_H
#define TS_DSP_H

#include <stdint.h>
#include "ts_tables.h"

#define TS_ENV_MAX (32767u << 16)

static inline int32_t ts_clamp(int32_t x, int32_t lo, int32_t hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/* Shift/subtract division.  A variable divide would pull a libgcc helper that
   traps through libc's raise(); freestanding modules have neither. */
static inline uint32_t ts_udiv(uint32_t n, uint32_t d) {
    uint32_t q = 0;
    uint64_t r = 0;
    int i;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    return q;
}

/* Volatile so the compiler cannot turn struct clears into memset calls. */
static inline void ts_zero(void *p, uint32_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

/* Interpolated 256-entry sine lookup; phase is Q0.32. */
static inline int32_t ts_sine(uint32_t phase) {
    uint32_t i = phase >> 24;
    int32_t  f = (int32_t)((phase >> 16) & 0xFFu);
    int32_t  a = ts_sine_q15[i];
    int32_t  b = ts_sine_q15[(i + 1u) & 0xFFu];
    return a + (((b - a) * f) >> 8);
}

/* Q15 oscillator; wave 0..3 = saw, square, triangle, sine. */
static inline int16_t ts_osc(uint8_t wave, uint32_t phase) {
    int32_t osc;
    switch (wave & 3u) {
    case 0:
        osc = ((int32_t)(phase >> 17) << 1) - 32768;
        break;
    case 1:
        osc = (phase & 0x80000000u) ? -32768 : 32767;
        break;
    case 2: {
        int32_t p = (int32_t)(phase >> 17);
        osc = (p < 16384) ? (p << 2) - 32768 : 98304 - (p << 2);
        break;
    }
    default:
        osc = ts_sine(phase);
        break;
    }
    return (int16_t)ts_clamp(osc, -32768, 32767);
}

/* Phase increment for a MIDI note at `samplerate`, Q0.32. */
static inline uint32_t ts_note_inc(uint8_t note, uint32_t samplerate) {
    uint32_t scale = ts_udiv(48000u << 16, samplerate);
    if (note > 127u) note = 127u;
    return (uint32_t)(((uint64_t)ts_note_inc_48k[note] * scale) >> 16);
}

/* Chamberlin state-variable low-pass.  f14 + q14 < 2.0 keeps it stable. */
typedef struct {
    int32_t low, band;
} ts_svf_t;

static inline int16_t ts_svf_lp(ts_svf_t *s, int32_t in, int32_t f14,
                                int32_t q14) {
    int32_t high;
    s->low += (f14 * s->band) >> 14;
    high = in - s->low - ((q14 * s->band) >> 14);
    high = ts_clamp(high, -131072, 131071);
    s->band += (f14 * high) >> 14;
    s->low  = ts_clamp(s->low,  -65536, 65535);
    s->band = ts_clamp(s->band, -65536, 65535);
    return (int16_t)ts_clamp(s->low, -32768, 32767);
}

/* Linear ADSR.  Level and steps are Q15.16; a plain Q15 step floors to 1 and
   caps every time at ~0.68 s at 48 kHz. */
enum { TS_ENV_OFF = 0, TS_ENV_ATTACK, TS_ENV_DECAY, TS_ENV_SUSTAIN, TS_ENV_RELEASE };

typedef struct {
    uint32_t attack, decay, release;  /* steps, Q15.16 */
    uint32_t sustain;                 /* level, Q15.16 */
} ts_env_cfg_t;

typedef struct {
    uint32_t level;  /* Q15.16 */
    uint32_t step;   /* release slope */
    uint8_t  stage;
} ts_env_t;

/* Param 0..127 -> 1..4001 ms, as a Q15.16 step. */
static inline uint32_t ts_env_time_step(uint32_t samplerate, uint8_t p) {
    uint32_t ms = 1u + ((uint32_t)p * (uint32_t)p * 4000u) / (127u * 127u);
    uint32_t n  = (ms * samplerate) / 1000u;
    uint32_t step;
    if (n == 0u) n = 1u;
    step = ts_udiv(TS_ENV_MAX, n);
    return step < 1u ? 1u : step;
}

static inline void ts_env_config(ts_env_cfg_t *c, uint32_t samplerate,
                                 uint8_t a, uint8_t d, uint8_t s, uint8_t r) {
    c->attack  = ts_env_time_step(samplerate, a);
    c->decay   = ts_env_time_step(samplerate, d);
    c->release = ts_env_time_step(samplerate, r);
    c->sustain = ((uint32_t)s * 258u) << 16;
}

static inline void ts_env_start(ts_env_t *e, int bypass) {
    e->level = bypass ? TS_ENV_MAX : 0;
    e->step  = 0;
    e->stage = bypass ? TS_ENV_SUSTAIN : TS_ENV_ATTACK;
}

static inline void ts_env_release(ts_env_t *e, const ts_env_cfg_t *c,
                                  int bypass) {
    if (e->stage == TS_ENV_OFF) return;
    if (bypass) {
        e->level = 0;
        e->stage = TS_ENV_OFF;
    } else {
        e->step  = c->release;
        e->stage = TS_ENV_RELEASE;
    }
}

static inline void ts_env_bypass(ts_env_t *e, int on) {
    if (on && e->stage != TS_ENV_OFF) {
        e->level = TS_ENV_MAX;
        e->stage = TS_ENV_SUSTAIN;
    }
}

static inline void ts_env_tick(ts_env_t *e, const ts_env_cfg_t *c, int bypass) {
    if (bypass) {
        if (e->stage != TS_ENV_OFF) e->level = TS_ENV_MAX;
        return;
    }
    switch (e->stage) {
    case TS_ENV_ATTACK:
        e->level += c->attack;
        if (e->level >= TS_ENV_MAX) { e->level = TS_ENV_MAX; e->stage = TS_ENV_DECAY; }
        break;
    case TS_ENV_DECAY:
        e->level = e->level <= c->decay ? 0u : e->level - c->decay;
        if (e->level <= c->sustain) { e->level = c->sustain; e->stage = TS_ENV_SUSTAIN; }
        break;
    case TS_ENV_SUSTAIN:
        e->level = c->sustain;
        break;
    case TS_ENV_RELEASE:
        if (e->level <= e->step) { e->level = 0; e->stage = TS_ENV_OFF; }
        else e->level -= e->step;
        break;
    default:
        e->level = 0;
        break;
    }
}

static inline int32_t ts_env_gain(const ts_env_t *e) {
    return (int32_t)(e->level >> 16);
}

#endif /* TS_DSP_H */
