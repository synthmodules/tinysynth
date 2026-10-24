/*
 * tinysynth.c - reference 8-voice integer synth.
 *
 * One oscillator -> Chamberlin low-pass -> cubic drive -> ADSR -> level.
 * Everything is Q15 audio and integer phase.  No libc, no malloc, no float.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "ts_tables.h"

enum {
    P_WAVE = 0, P_CUTOFF, P_RESO, P_ATTACK, P_DECAY,
    P_SUSTAIN, P_RELEASE, P_DRIVE, P_LEVEL, P_COUNT
};

enum { ENV_OFF = 0, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };

/* Q15 level with 16 fractional bits.  A plain Q15 step floors to 1, which
   would cap every attack/decay/release at ~0.68 s at 48 kHz. */
#define TS_ENV_MAX (32767u << 16)

typedef struct {
    uint32_t phase;     /* Q0.32 */
    uint32_t inc;       /* Q0.32, unbent */
    uint32_t bent;      /* Q0.32 with pitch bend applied */
    int32_t  low, band; /* filter state */
    uint32_t env;       /* Q15.16 */
    uint32_t env_step;  /* release slope, Q15.16 */
    uint8_t  stage;
    uint8_t  note;
    uint8_t  vel;
    uint32_t age;
} ts_voice_t;

struct ts_synth {
    uint32_t  sr;
    uint32_t  note_inc[128]; /* rescaled from the 48 kHz table at init */
    uint32_t  note_scale;    /* (48000 << 16) / sr */
    uint32_t  phase_scale;   /* (1 << 31) / sr */
    ts_voice_t voice[TS_MAX_VOICES];
    uint8_t   param[P_COUNT];
    int32_t   f14, q14;      /* filter coefficients */
    uint32_t  attack_step, decay_step, release_step;
    uint32_t  sustain;       /* Q15.16 */
    int32_t   drive, level;
    int32_t   bend_ratio;    /* Q15, 32768 = no bend */
    uint8_t   bypass;        /* host owns the envelope */
    uint8_t   last_note;
    uint32_t  counter;
};

static const ts_param_t ts_params[P_COUNT] = {
    { 0,   3,   0,   0, TS_PTYPE_ENUM, 0, "WAVE"    },
    { 0, 127,  64,  96, TS_PTYPE_NONE, 0, "CUTOFF"  },
    { 0, 127,   0,   0, TS_PTYPE_NONE, 0, "RESON"   },
    { 0, 127,   0,   8, TS_PTYPE_NONE, 0, "ATTACK"  },
    { 0, 127,   0,  40, TS_PTYPE_NONE, 0, "DECAY"   },
    { 0, 127,   0, 100, TS_PTYPE_NONE, 0, "SUSTAIN" },
    { 0, 127,   0,  32, TS_PTYPE_NONE, 0, "RELEASE" },
    { 0, 127,   0,   0, TS_PTYPE_NONE, 0, "DRIVE"   },
    { 0, 127,   0, 100, TS_PTYPE_NONE, 0, "LEVEL"   }
};

/* floor(32768 / n), so the render loop needs no divide. */
static const int32_t ts_gain_div[TS_MAX_VOICES] = {
    32768, 16384, 10922, 8192, 6553, 5461, 4681, 4096
};

/* Room for the opaque instance.  Checked at compile time. */
typedef char ts_instance_fits[
    (sizeof(struct ts_synth) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

/* ---------------------------------------------------------------- helpers */

static int32_t ts_clamp(int32_t x, int32_t lo, int32_t hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static int32_t ts_sine(uint32_t phase) {
    uint32_t i = phase >> 24;
    int32_t  f = (int32_t)((phase >> 16) & 0xFFu);
    int32_t  a = ts_sine_q15[i];
    int32_t  b = ts_sine_q15[(i + 1u) & 0xFFu];
    return a + (((b - a) * f) >> 8);
}

/* Shift/subtract division.  A variable divide would pull a libgcc helper that
   traps through libc's raise(); freestanding modules have neither.  Control
   rate only, so the loop does not matter. */
static uint32_t ts_udiv(uint32_t n, uint32_t d) {
    uint32_t q = 0;
    uint64_t r = 0;
    int i;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    return q;
}

/* Param 0..127 -> 1..4001 ms, returned as a Q15.16 step.  Quadratic so short
   times get knob travel. */
static uint32_t ts_step(const struct ts_synth *s, uint8_t p) {
    uint32_t ms = 1u + ((uint32_t)p * (uint32_t)p * 4000u) / (127u * 127u);
    uint32_t n  = (ms * s->sr) / 1000u;
    uint32_t step;
    if (n == 0u) n = 1u;
    step = ts_udiv(TS_ENV_MAX, n);
    return step < 1u ? 1u : step;
}

static void ts_recalc_filter(struct ts_synth *s) {
    int32_t  p  = s->param[P_CUTOFF];
    int32_t  r  = s->param[P_RESO];
    uint32_t fc = 40u + ((uint32_t)p * (uint32_t)p * 6960u) / (127u * 127u);
    /* phase_scale = 2^31 / sr, so this is the old (fc << 31) / sr. */
    uint32_t ph = fc * s->phase_scale;
    int32_t  f  = ts_sine(ph);   /* Q15 value == 2*sin() in Q14 units */

    /* f + q must stay below 2.0 for the Chamberlin filter. */
    s->f14 = ts_clamp(f, 1, 15000);
    s->q14 = 16384 - (r * 12288) / 127;   /* 1.0 .. 0.25 */
}

static void ts_recalc_env(struct ts_synth *s) {
    s->attack_step  = ts_step(s, s->param[P_ATTACK]);
    s->decay_step   = ts_step(s, s->param[P_DECAY]);
    s->release_step = ts_step(s, s->param[P_RELEASE]);
    s->sustain      = ((uint32_t)s->param[P_SUSTAIN] * 258u) << 16;
}

static uint32_t ts_bent(const struct ts_synth *s, uint32_t inc) {
    if (s->bend_ratio == 32768) return inc;
    return (uint32_t)(((uint64_t)inc * (uint32_t)s->bend_ratio) >> 15);
}

/* ------------------------------------------------------------------ params */

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_synth *s = (struct ts_synth *)self;
    const ts_param_t *d;
    if (!s || id >= P_COUNT) return;
    d = &ts_params[id];
    value = ts_clamp(value, d->min, d->max);
    s->param[id] = (uint8_t)value;

    switch (id) {
    case P_CUTOFF:
    case P_RESO:
        ts_recalc_filter(s);
        break;
    case P_ATTACK:
    case P_DECAY:
    case P_SUSTAIN:
    case P_RELEASE:
        ts_recalc_env(s);
        break;
    case P_DRIVE:
        s->drive = value * 258;
        break;
    case P_LEVEL:
        s->level = value * 258;
        break;
    default:
        break;
    }
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_synth *s = (struct ts_synth *)self;
    return (s && id < P_COUNT) ? s->param[id] : 0;
}

/* ------------------------------------------------------------------ voices */

static void ts_voice_start(struct ts_synth *s, uint8_t i,
                           uint8_t note, uint8_t vel) {
    ts_voice_t *v = &s->voice[i];
    if (note > 127) note = 127;
    if (vel > 127) vel = 127;
    v->phase = 0;
    v->inc   = s->note_inc[note];
    v->bent  = ts_bent(s, v->inc);
    v->low = v->band = 0;
    v->env = s->bypass ? TS_ENV_MAX : 0;
    v->env_step = 0;
    v->stage = s->bypass ? ENV_SUSTAIN : ENV_ATTACK;
    v->note = note;
    v->vel = vel;
    v->age = ++s->counter;
    s->last_note = note;
}

static void ts_voice_release(struct ts_synth *s, ts_voice_t *v) {
    if (v->stage == ENV_OFF) return;
    if (s->bypass) {
        v->env = 0;
        v->stage = ENV_OFF;
    } else {
        v->env_step = s->release_step;
        v->stage = ENV_RELEASE;
    }
}

static uint8_t ts_alloc_voice(struct ts_synth *s) {
    int      free_i = -1, rel_i = -1;
    uint32_t oldest_age = 0;
    uint8_t  oldest = 0;
    uint8_t  i;

    for (i = 0; i < TS_MAX_VOICES; i++) {
        ts_voice_t *v = &s->voice[i];
        if (v->stage == ENV_OFF) { free_i = i; break; }
        if (v->stage == ENV_RELEASE && rel_i < 0) rel_i = i;
        if (i == 0 || v->age < oldest_age) {
            oldest_age = v->age;
            oldest = i;
        }
    }
    if (free_i >= 0) return (uint8_t)free_i;
    if (rel_i >= 0) return (uint8_t)rel_i;
    return oldest;
}

static void ts_env_step(struct ts_synth *s, ts_voice_t *v) {
    if (s->bypass) {
        if (v->stage != ENV_OFF) v->env = TS_ENV_MAX;
        return;
    }
    switch (v->stage) {
    case ENV_ATTACK:
        v->env += s->attack_step;
        if (v->env >= TS_ENV_MAX) { v->env = TS_ENV_MAX; v->stage = ENV_DECAY; }
        break;
    case ENV_DECAY:
        v->env = v->env <= s->decay_step ? 0u : v->env - s->decay_step;
        if (v->env <= s->sustain) { v->env = s->sustain; v->stage = ENV_SUSTAIN; }
        break;
    case ENV_SUSTAIN:
        v->env = s->sustain;
        break;
    case ENV_RELEASE:
        if (v->env <= v->env_step) { v->env = 0; v->stage = ENV_OFF; }
        else v->env -= v->env_step;
        break;
    default:
        v->env = 0;
        break;
    }
}

static int16_t ts_voice_sample(struct ts_synth *s, ts_voice_t *v) {
    int32_t osc, high, y;

    if (v->stage == ENV_OFF) return 0;

    v->phase += v->bent;

    switch (s->param[P_WAVE] & 3u) {
    case 0: /* saw */
        osc = ((int32_t)(v->phase >> 17) << 1) - 32768;
        break;
    case 1: /* square */
        osc = (v->phase & 0x80000000u) ? -32768 : 32767;
        break;
    case 2: { /* triangle */
        int32_t p = (int32_t)(v->phase >> 17);
        osc = (p < 16384) ? (p << 2) - 32768 : 98304 - (p << 2);
        if (osc > 32767) osc = 32767;
        break;
    }
    default: /* sine */
        osc = ts_sine(v->phase);
        break;
    }

    /* Chamberlin state-variable low-pass. */
    v->low += (s->f14 * v->band) >> 14;
    high = osc - v->low - ((s->q14 * v->band) >> 14);
    high = ts_clamp(high, -131072, 131071);
    v->band += (s->f14 * high) >> 14;
    v->low  = ts_clamp(v->low,  -65536, 65535);
    v->band = ts_clamp(v->band, -65536, 65535);
    y = ts_clamp(v->low, -32768, 32767);

    /* Cubic soft clip, blended in by DRIVE. */
    if (s->drive) {
        int32_t x2  = (y * y) >> 15;
        int32_t x3  = (x2 * y) >> 15;
        int32_t sat = (3 * y - x3) >> 1;
        y += ((sat - y) * s->drive) >> 15;
        y = ts_clamp(y, -32768, 32767);
    }

    ts_env_step(s, v);
    y = (y * (int32_t)(v->env >> 16)) >> 15;
    y = (y * ((int32_t)v->vel * 258)) >> 15;
    y = (y * s->level) >> 15;
    return (int16_t)ts_clamp(y, -32768, 32767);
}

/* ---------------------------------------------------------------- public API */

/* Volatile so the compiler cannot turn the struct clear into a memset call.
   Modules are linked freestanding and may have no libc to resolve one. */
static void ts_zero(void *p, uint32_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

static int8_t ts_init_impl(void *self, const ts_desc_t *desc) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;

    if (!s || !desc) return -1;
    if (desc->samplerate < 8000u || desc->samplerate > 192000u) return -1;

    ts_zero(s, sizeof *s);
    s->sr = desc->samplerate;
    /* Reciprocal scale avoids a 64-bit divide per table entry. */
    s->note_scale  = ts_udiv(48000u << 16, s->sr);
    s->phase_scale = ts_udiv(1u << 31, s->sr);
    for (i = 0; i < 128; i++)
        s->note_inc[i] = (uint32_t)(((uint64_t)ts_note_inc_48k[i]
                                     * s->note_scale) >> 16);
    s->bend_ratio = 32768;
    s->last_note  = 60;
    for (i = 0; i < P_COUNT; i++)
        ts_set_param_impl(s, i, ts_params[i].init);
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MAX_VOICES; i++)
        ts_zero(&s->voice[i], sizeof s->voice[i]);
    s->counter   = 0;
    s->last_note = 60;
}

static void ts_render_impl(void *self, ts_q15_t *out, uint32_t frames) {
    struct ts_synth *s = (struct ts_synth *)self;
    int32_t gain = 32768;
    uint32_t f;
    uint8_t i, active = 0;

    if (!s || !out) return;

    /* Normalise by the sounding voices so one note is not 18 dB down and
     * eight do not clip.  The gain is fixed for the block. */
    for (i = 0; i < TS_MAX_VOICES; i++)
        if (s->voice[i].stage != ENV_OFF) active++;
    if (active > 1) gain = ts_gain_div[active - 1];

    for (f = 0; f < frames; f++) {
        int32_t sum = 0;
        for (i = 0; i < TS_MAX_VOICES; i++)
            sum += ts_voice_sample(s, &s->voice[i]);
        out[f] = (ts_q15_t)ts_clamp((sum * gain) >> 15, -32768, 32767);
    }
}

static void ts_render_voice_impl(void *self, uint8_t voice, ts_q15_t *out,
                                 uint32_t frames, uint32_t stride) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint32_t f;
    if (!s || !out || stride == 0u || voice >= TS_MAX_VOICES) return;
    for (f = 0; f < frames; f++)
        out[f * stride] = ts_voice_sample(s, &s->voice[voice]);
}

static void ts_note_on_impl(void *self, uint8_t note, uint8_t velocity) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s) return;
    ts_voice_start(s, ts_alloc_voice(s), note, velocity);
}

static void ts_note_off_impl(void *self, uint8_t note) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MAX_VOICES; i++)
        if (s->voice[i].note == note) ts_voice_release(s, &s->voice[i]);
}

static void ts_all_notes_off_impl(void *self) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MAX_VOICES; i++)
        ts_voice_release(s, &s->voice[i]);
}

static void ts_voice_on_impl(void *self, uint8_t voice,
                             uint8_t note, uint8_t velocity) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s || voice >= TS_MAX_VOICES) return;
    ts_voice_start(s, voice, note, velocity);
}

static void ts_voice_off_impl(void *self, uint8_t voice) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s || voice >= TS_MAX_VOICES) return;
    ts_voice_release(s, &s->voice[voice]);
}

static void ts_voice_pitch_impl(void *self, uint8_t voice, uint32_t note_q16) {
    struct ts_synth *s = (struct ts_synth *)self;
    ts_voice_t *v;
    uint32_t n, frac, a, b;
    if (!s || voice >= TS_MAX_VOICES) return;
    if (note_q16 > (127u << 16)) note_q16 = 127u << 16;
    n    = note_q16 >> 16;
    frac = note_q16 & 0xFFFFu;
    a    = s->note_inc[n];
    b    = s->note_inc[n < 127u ? n + 1u : 127u];
    v    = &s->voice[voice];
    v->inc  = a + (uint32_t)(((uint64_t)(b - a) * frac) >> 16);
    v->bent = ts_bent(s, v->inc);
}

static void ts_pitch_bend_impl(void *self, uint16_t bend) {
    struct ts_synth *s = (struct ts_synth *)self;
    int32_t cents, ratio;
    uint8_t i;
    if (!s) return;
    cents = ((int32_t)bend - 8192) * 200 / 8192;   /* -200..+200 cents */
    ratio = 32768 + cents * 19;                     /* 2^(c/1200) approx */
    s->bend_ratio = ts_clamp(ratio, 16384, 49152);
    for (i = 0; i < TS_MAX_VOICES; i++)
        s->voice[i].bent = ts_bent(s, s->voice[i].inc);
}

static void ts_gate_on_impl(void *self, uint8_t velocity) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s) return;
    ts_voice_start(s, ts_alloc_voice(s), s->last_note, velocity);
}

static void ts_gate_off_impl(void *self) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MAX_VOICES; i++)
        if (s->voice[i].note == s->last_note)
            ts_voice_release(s, &s->voice[i]);
}

static void ts_noop_u8(void *self, uint8_t a) { (void)self; (void)a; }
static void ts_noop_u8_u8(void *self, uint8_t a, uint8_t b) {
    (void)self; (void)a; (void)b;
}
static void ts_noop_u32(void *self, uint32_t a) { (void)self; (void)a; }

static void ts_set_env_bypass_impl(void *self, uint8_t bypass) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    s->bypass = bypass ? 1u : 0u;
    for (i = 0; i < TS_MAX_VOICES; i++) {
        if (s->bypass && s->voice[i].stage != ENV_OFF) {
            s->voice[i].stage = ENV_SUSTAIN;
            s->voice[i].env = TS_ENV_MAX;
        }
    }
}

static const ts_module_t ts_module_desc = {
    TS_ABI_VERSION,
    (uint32_t)sizeof(ts_module_t),
    "Tiny",
    (uint8_t)P_COUNT,
    (uint8_t)TS_MAX_VOICES,
    (uint16_t)TS_MAX_FRAMES,
    ts_params,
    (uint32_t)sizeof(struct ts_synth),
    ts_init_impl,
    ts_reset_impl,
    ts_render_impl,
    ts_render_voice_impl,
    ts_set_param_impl,
    ts_get_param_impl,
    ts_note_on_impl,
    ts_note_off_impl,
    ts_all_notes_off_impl,
    ts_voice_on_impl,
    ts_voice_off_impl,
    ts_voice_pitch_impl,
    ts_pitch_bend_impl,
    ts_noop_u8,        /* channel pressure */
    ts_noop_u8_u8,     /* aftertouch */
    ts_gate_on_impl,
    ts_gate_off_impl,
    ts_noop_u32,       /* tempo */
    ts_set_env_bypass_impl
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
