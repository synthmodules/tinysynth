/*
 * modules/drums/module.c - kick and snare on the GM notes.
 *
 * 36 (bass drum 1) and 38 (acoustic snare) are one-shot voices: note-on
 * triggers, the sound decays by itself and never sustains.  Note-off is
 * therefore ignored; voice_off() and all_notes_off() stop a voice at once.
 *
 * This is the second worked example: a module whose parameter list, voice
 * behaviour and note map are nothing like modules/tiny's.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_dsp.h"

#define TS_GM_KICK  36u
#define TS_GM_SNARE 38u

/* Full-scale amplitude in Q15.16, the same convention as ts_env_t. */
#define TS_AMP_MAX  (32768u << 16)

enum { V_KICK = 0, V_SNARE };

typedef struct {
    uint8_t  type;
    uint8_t  active;
    uint8_t  note;
    uint32_t phase;
    uint32_t inc;
    uint32_t base_inc;
    uint32_t start_inc;
    uint32_t pitch_env;    /* Q15, 32768 -> 0 */
    uint32_t pitch_step;
    uint32_t amp;          /* Q15.16, TS_AMP_MAX -> 0 */
    uint32_t amp_step;
    int32_t  click;        /* Q15 */
    uint32_t click_step;
    uint32_t noise;
    int32_t  last_noise;
    uint32_t age;
} ts_voice_t;

struct ts_drums {
    uint32_t   sr;
    uint32_t   phase_scale;   /* (1 << 31) / sr */
    ts_voice_t voice[TS_MODULE_VOICES];
    uint8_t    param[TS_P_COUNT];
    uint32_t   k_base_inc, k_pitch_step, k_amp_step;
    uint32_t   s_base_inc, s_amp_step;
    uint32_t   click_step;
    int32_t    k_tone, k_level, s_tone, s_level;
    uint8_t    bypass;        /* kept for the ABI; one-shots ignore it */
    uint8_t    last_note;
    uint32_t   counter;
};

typedef char ts_instance_fits[
    (sizeof(struct ts_drums) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

static const ts_param_t ts_params[TS_P_COUNT] = {
    TS_MODULE_PARAMS(TS_ROW_ONE)
};

/* One full-scale Q15.16 step per `ms` of decay, at this sample rate. */
static uint32_t ts_step_ms(uint32_t sr, uint32_t ms) {
    uint32_t n = (ms * sr) / 1000u;
    if (n == 0u) n = 1u;
    return ts_udiv(TS_AMP_MAX, n);
}

static uint32_t ts_xorshift(uint32_t x) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

/* ------------------------------------------------------------------ params */

static void ts_recalc(struct ts_drums *s, uint8_t id, int32_t value) {
    uint32_t p = (uint32_t)value;

    switch (id) {
    case TS_P_KTUNE:                       /* 35..110 Hz */
        s->k_base_inc = (35u + (p * 75u) / 127u) * s->phase_scale;
        break;
    case TS_P_STUNE:                       /* 120..320 Hz body */
        s->s_base_inc = (120u + (p * 200u) / 127u) * s->phase_scale;
        break;
    case TS_P_KDECAY:                      /* 20..1200 ms */
        s->k_amp_step = ts_step_ms(s->sr, 20u + (p * p * 1180u) / 16129u);
        break;
    case TS_P_SDECAY:                      /* 20..800 ms */
        s->s_amp_step = ts_step_ms(s->sr, 20u + (p * p * 780u) / 16129u);
        break;
    case TS_P_KTONE:
        s->k_tone = value * 258;
        break;
    case TS_P_KLEVEL:
        s->k_level = value * 258;
        break;
    case TS_P_STONE:                       /* noise amount */
        s->s_tone = value * 258;
        break;
    case TS_P_SLEVEL:
        s->s_level = value * 258;
        break;
    default:
        break;
    }
}

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_drums *s = (struct ts_drums *)self;
    if (!s || id >= TS_P_COUNT) return;
    value = ts_clamp(value, ts_params[id].min, ts_params[id].max);
    s->param[id] = (uint8_t)value;
    ts_recalc(s, id, value);
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_drums *s = (struct ts_drums *)self;
    return (s && id < TS_P_COUNT) ? s->param[id] : 0;
}

/* ------------------------------------------------------------------ voices */

static uint8_t ts_alloc_voice(struct ts_drums *s) {
    uint8_t  i, oldest = 0;
    uint32_t oldest_age = 0;

    for (i = 0; i < TS_MODULE_VOICES; i++) {
        if (!s->voice[i].active) return i;
        if (i == 0 || s->voice[i].age < oldest_age) {
            oldest_age = s->voice[i].age;
            oldest = i;
        }
    }
    return oldest;
}

static void ts_voice_start(struct ts_drums *s, uint8_t i, uint8_t note) {
    ts_voice_t *v = &s->voice[i];
    uint8_t type;

    if (note == TS_GM_KICK)       type = V_KICK;
    else if (note == TS_GM_SNARE) type = V_SNARE;
    else { v->active = 0; return; }

    ts_zero(v, sizeof *v);
    v->type     = type;
    v->active   = 1;
    v->note     = note;
    v->amp      = TS_AMP_MAX;
    v->age      = ++s->counter;
    /* xorshift never leaves zero, and every voice gets a different seed. */
    v->noise    = 0x9E3779B9u ^ ((uint32_t)i * 0x85EBCA6Bu);

    if (type == V_KICK) {
        v->base_inc  = s->k_base_inc;
        v->start_inc = s->k_base_inc * 3u;   /* pitch sweep from 3x */
        v->inc       = v->start_inc;
        v->pitch_env = 32768u;
        v->pitch_step = s->k_pitch_step;
        v->amp_step  = s->k_amp_step;
        v->click     = s->k_tone;
        v->click_step = s->click_step;
    } else {
        v->base_inc = s->s_base_inc;
        v->inc      = s->s_base_inc;
        v->amp_step = s->s_amp_step;
    }
    s->last_note = note;
}

static int16_t ts_voice_sample(struct ts_drums *s, ts_voice_t *v) {
    int32_t  y;
    uint32_t a, gain;

    if (!v->active) return 0;

    v->phase += v->inc;

    if (v->type == V_KICK) {
        if (v->pitch_env) {
            uint32_t diff = v->start_inc - v->base_inc;
            v->pitch_env = v->pitch_env > v->pitch_step
                         ? v->pitch_env - v->pitch_step : 0u;
            v->inc = v->base_inc +
                (uint32_t)(((uint64_t)diff * v->pitch_env) >> 15);
        }
        y = ts_sine(v->phase);
        if (v->click) {                       /* short noise click */
            v->noise = ts_xorshift(v->noise);
            y += ((int32_t)(int16_t)(v->noise >> 16) * v->click) >> 15;
            v->click = v->click > (int32_t)v->click_step
                     ? v->click - (int32_t)v->click_step : 0;
        }
        y = (y * s->k_level) >> 15;
    } else {
        int32_t n, hp;                        /* one-pole high-passed noise */
        v->noise = ts_xorshift(v->noise);
        n = (int32_t)(int16_t)(v->noise >> 16);
        hp = (n - v->last_noise) >> 1;
        v->last_noise = n;
        y = (hp * (32768 - s->s_tone) + ts_sine(v->phase) * s->s_tone) >> 15;
        y = (y * s->s_level) >> 15;
    }

    /* Square-law fade: a linear ramp sounds like a gate, this does not. */
    a = v->amp >> 16;
    gain = (a * a) >> 15;
    y = (y * (int32_t)gain) >> 15;

    v->amp = v->amp > v->amp_step ? v->amp - v->amp_step : 0u;
    if (v->amp == 0u) v->active = 0;
    return (int16_t)ts_clamp(y, -32768, 32767);
}

/* ---------------------------------------------------------------- public API */

static int8_t ts_init_impl(void *self, const ts_desc_t *desc) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint8_t i;

    if (!s || !desc) return -1;
    if (desc->samplerate < 8000u || desc->samplerate > 192000u) return -1;

    ts_zero(s, sizeof *s);
    s->sr          = desc->samplerate;
    s->phase_scale = ts_udiv(1u << 31, s->sr);
    s->k_pitch_step = ts_udiv(32768u, (45u * s->sr) / 1000u);  /* 45 ms */
    s->click_step   = ts_udiv(32768u, (6u * s->sr) / 1000u);   /* 6 ms */
    s->last_note    = TS_GM_KICK;
    for (i = 0; i < TS_P_COUNT; i++)
        ts_set_param_impl(s, i, ts_params[i].init);
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_zero(&s->voice[i], sizeof s->voice[i]);
    s->counter   = 0;
    s->last_note = TS_GM_KICK;
}

static void ts_render_impl(void *self, ts_q15_t *out, uint32_t frames) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint32_t f;
    uint8_t i;

    if (!s || !out) return;
    for (f = 0; f < frames; f++) {
        int32_t sum = 0;
        for (i = 0; i < TS_MODULE_VOICES; i++)
            sum += ts_voice_sample(s, &s->voice[i]);
        out[f] = (ts_q15_t)ts_clamp(sum, -32768, 32767);
    }
}

static void ts_render_voice_impl(void *self, uint8_t voice, ts_q15_t *out,
                                 uint32_t frames, uint32_t stride) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint32_t f;
    if (!s || !out || stride == 0u || voice >= TS_MODULE_VOICES) return;
    for (f = 0; f < frames; f++)
        out[f * stride] = ts_voice_sample(s, &s->voice[voice]);
}

static void ts_note_on_impl(void *self, uint8_t note, uint8_t velocity) {
    struct ts_drums *s = (struct ts_drums *)self;
    (void)velocity;
    if (!s) return;
    if (note != TS_GM_KICK && note != TS_GM_SNARE) return;
    ts_voice_start(s, ts_alloc_voice(s), note);
}

/* One-shots decay on their own; note-off has nothing to do. */
static void ts_note_off_impl(void *self, uint8_t note) {
    (void)self; (void)note;
}

static void ts_all_notes_off_impl(void *self) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++) s->voice[i].active = 0;
}

static void ts_voice_on_impl(void *self, uint8_t voice,
                             uint8_t note, uint8_t velocity) {
    struct ts_drums *s = (struct ts_drums *)self;
    (void)velocity;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_voice_start(s, voice, note);
}

static void ts_voice_off_impl(void *self, uint8_t voice) {
    struct ts_drums *s = (struct ts_drums *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    s->voice[voice].active = 0;
}

static void ts_voice_pitch_impl(void *self, uint8_t voice, uint32_t note_q16) {
    (void)self; (void)voice; (void)note_q16;   /* drums do not track pitch */
}

static void ts_pitch_bend_impl(void *self, uint16_t bend) {
    (void)self; (void)bend;
}

static void ts_channel_pressure_impl(void *self, uint8_t pressure) {
    (void)self; (void)pressure;
}

static void ts_aftertouch_impl(void *self, uint8_t note, uint8_t pressure) {
    (void)self; (void)note; (void)pressure;
}

static void ts_gate_on_impl(void *self, uint8_t velocity) {
    struct ts_drums *s = (struct ts_drums *)self;
    (void)velocity;
    if (!s) return;
    ts_voice_start(s, ts_alloc_voice(s), s->last_note);
}

static void ts_gate_off_impl(void *self) {
    struct ts_drums *s = (struct ts_drums *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == s->last_note) s->voice[i].active = 0;
}

static void ts_set_tempo_impl(void *self, uint32_t tempo) {
    (void)self; (void)tempo;
}

static void ts_set_env_bypass_impl(void *self, uint8_t bypass) {
    struct ts_drums *s = (struct ts_drums *)self;
    if (s) s->bypass = bypass ? 1u : 0u;
}

static const ts_module_t ts_module_desc = {
    TS_ABI_VERSION,
    (uint32_t)sizeof(ts_module_t),
    TS_MODULE_NAME,
    (uint8_t)TS_P_COUNT,
    (uint8_t)TS_MODULE_VOICES,
    (uint16_t)TS_MAX_FRAMES,
    ts_params,
    (uint32_t)sizeof(struct ts_drums),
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
    ts_channel_pressure_impl,
    ts_aftertouch_impl,
    ts_gate_on_impl,
    ts_gate_off_impl,
    ts_set_tempo_impl,
    ts_set_env_bypass_impl,
    ts_param_value_str, /* no words here yet; the hook is what a host reads */
    /* ports: no audio input, one mono bus from render(). */
    0u, 1u, NULL, 0u, NULL
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
