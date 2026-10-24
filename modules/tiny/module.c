/*
 * modules/tiny/module.c - reference tinysynth module.
 *
 * One oscillator -> Chamberlin low-pass -> cubic drive -> ADSR -> level.
 * Q15 audio, integer phase, no libc, no malloc, no float.
 *
 * This is the worked example for the framework.  Start a new module from
 * modules/template rather than editing this one.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_dsp.h"

/* TS_P_* and TS_P_COUNT come from config.h.  The parameter table is expanded
 * from the same X-macro, so a parameter is declared exactly once. */

static const ts_param_t ts_params[TS_P_COUNT] = {
    TS_MODULE_PARAMS(TS_ROW_ONE)
};

/* floor(32768 / n), so the render loop needs no divide. */
static const int32_t ts_gain_div[TS_MAX_VOICES] = {
    32768, 16384, 10922, 8192, 6553, 5461, 4681, 4096
};

typedef struct {
    uint32_t phase;     /* Q0.32 */
    uint32_t inc;       /* Q0.32, unbent */
    uint32_t bent;      /* Q0.32 with pitch bend applied */
    ts_svf_t svf;
    ts_env_t env;
    uint8_t  note;
    uint8_t  vel;
    uint32_t age;
} ts_voice_t;

struct ts_synth {
    uint32_t  sr;
    uint32_t  note_inc[128]; /* rescaled from the 48 kHz table at init */
    uint32_t  note_scale;    /* (48000 << 16) / sr */
    uint32_t  phase_scale;   /* (1 << 31) / sr */
    ts_voice_t voice[TS_MODULE_VOICES];
    uint8_t   param[TS_P_COUNT];
    int32_t   f14, q14;      /* filter coefficients */
    ts_env_cfg_t env_cfg;
    int32_t   drive, level;
    int32_t   bend_ratio;    /* Q15, 32768 = no bend */
    uint8_t   bypass;        /* host owns the envelope */
    uint8_t   last_note;
    uint32_t  counter;
};

/* Room for the opaque instance.  Checked at compile time. */
typedef char ts_instance_fits[
    (sizeof(struct ts_synth) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

/* ------------------------------------------------------------------ helpers */

static void ts_recalc_filter(struct ts_synth *s) {
    int32_t  p  = s->param[TS_P_CUTOFF];
    int32_t  r  = s->param[TS_P_RESON];
    uint32_t fc = 40u + ((uint32_t)p * (uint32_t)p * 6960u) / (127u * 127u);
    /* phase_scale = 2^31 / sr, so this is (fc << 31) / sr. */
    uint32_t ph = fc * s->phase_scale;
    int32_t  f  = ts_sine(ph);   /* Q15 value == 2*sin() in Q14 units */

    /* f + q must stay below 2.0 for the Chamberlin filter. */
    s->f14 = ts_clamp(f, 1, 15000);
    s->q14 = 16384 - (r * 12288) / 127;   /* 1.0 .. 0.25 */
}

static void ts_recalc_env(struct ts_synth *s) {
    ts_env_config(&s->env_cfg, s->sr,
                  s->param[TS_P_ATTACK], s->param[TS_P_DECAY],
                  s->param[TS_P_SUSTAIN], s->param[TS_P_RELEASE]);
}

static uint32_t ts_bent(const struct ts_synth *s, uint32_t inc) {
    if (s->bend_ratio == 32768) return inc;
    return (uint32_t)(((uint64_t)inc * (uint32_t)s->bend_ratio) >> 15);
}

/* ------------------------------------------------------------------ params */

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_synth *s = (struct ts_synth *)self;
    const ts_param_t *d;
    if (!s || id >= TS_P_COUNT) return;
    d = &ts_params[id];
    value = ts_clamp(value, d->min, d->max);
    s->param[id] = (uint8_t)value;

    switch (id) {
    case TS_P_CUTOFF:
    case TS_P_RESON:
        ts_recalc_filter(s);
        break;
    case TS_P_ATTACK:
    case TS_P_DECAY:
    case TS_P_SUSTAIN:
    case TS_P_RELEASE:
        ts_recalc_env(s);
        break;
    case TS_P_DRIVE:
        s->drive = value * 258;
        break;
    case TS_P_LEVEL:
        s->level = value * 258;
        break;
    default:
        break;
    }
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_synth *s = (struct ts_synth *)self;
    return (s && id < TS_P_COUNT) ? s->param[id] : 0;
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
    v->svf.low = v->svf.band = 0;
    ts_env_start(&v->env, s->bypass);
    v->note = note;
    v->vel = vel;
    v->age = ++s->counter;
    s->last_note = note;
}

static void ts_voice_release(struct ts_synth *s, ts_voice_t *v) {
    ts_env_release(&v->env, &s->env_cfg, s->bypass);
}

static uint8_t ts_alloc_voice(struct ts_synth *s) {
    int      free_i = -1, rel_i = -1;
    uint32_t oldest_age = 0;
    uint8_t  oldest = 0;
    uint8_t  i;

    for (i = 0; i < TS_MODULE_VOICES; i++) {
        ts_voice_t *v = &s->voice[i];
        if (v->env.stage == TS_ENV_OFF) { free_i = i; break; }
        if (v->env.stage == TS_ENV_RELEASE && rel_i < 0) rel_i = i;
        if (i == 0 || v->age < oldest_age) {
            oldest_age = v->age;
            oldest = i;
        }
    }
    if (free_i >= 0) return (uint8_t)free_i;
    if (rel_i >= 0) return (uint8_t)rel_i;
    return oldest;
}

static int16_t ts_voice_sample(struct ts_synth *s, ts_voice_t *v) {
    int32_t osc, y;

    if (v->env.stage == TS_ENV_OFF) return 0;

    v->phase += v->bent;
    osc = ts_osc(s->param[TS_P_WAVE], v->phase);
    y = ts_svf_lp(&v->svf, osc, s->f14, s->q14);

    /* Cubic soft clip, blended in by DRIVE. */
    if (s->drive) {
        int32_t x2  = (y * y) >> 15;
        int32_t x3  = (x2 * y) >> 15;
        int32_t sat = (3 * y - x3) >> 1;
        y += ((sat - y) * s->drive) >> 15;
        y = ts_clamp(y, -32768, 32767);
    }

    ts_env_tick(&v->env, &s->env_cfg, s->bypass);
    y = (y * ts_env_gain(&v->env)) >> 15;
    y = (y * ((int32_t)v->vel * 258)) >> 15;
    y = (y * s->level) >> 15;
    return (int16_t)ts_clamp(y, -32768, 32767);
}

/* ---------------------------------------------------------------- public API */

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
    for (i = 0; i < TS_P_COUNT; i++)
        ts_set_param_impl(s, i, ts_params[i].init);
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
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
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].env.stage != TS_ENV_OFF) active++;
    if (active > 1) gain = ts_gain_div[active - 1];

    for (f = 0; f < frames; f++) {
        int32_t sum = 0;
        for (i = 0; i < TS_MODULE_VOICES; i++)
            sum += ts_voice_sample(s, &s->voice[i]);
        out[f] = (ts_q15_t)ts_clamp((sum * gain) >> 15, -32768, 32767);
    }
}

static void ts_render_voice_impl(void *self, uint8_t voice, ts_q15_t *out,
                                 uint32_t frames, uint32_t stride) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint32_t f;
    if (!s || !out || stride == 0u || voice >= TS_MODULE_VOICES) return;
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
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == note) ts_voice_release(s, &s->voice[i]);
}

static void ts_all_notes_off_impl(void *self) {
    struct ts_synth *s = (struct ts_synth *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_voice_release(s, &s->voice[i]);
}

static void ts_voice_on_impl(void *self, uint8_t voice,
                             uint8_t note, uint8_t velocity) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_voice_start(s, voice, note, velocity);
}

static void ts_voice_off_impl(void *self, uint8_t voice) {
    struct ts_synth *s = (struct ts_synth *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_voice_release(s, &s->voice[voice]);
}

static void ts_voice_pitch_impl(void *self, uint8_t voice, uint32_t note_q16) {
    struct ts_synth *s = (struct ts_synth *)self;
    ts_voice_t *v;
    uint32_t n, frac, a, b;
    if (!s || voice >= TS_MODULE_VOICES) return;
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
    for (i = 0; i < TS_MODULE_VOICES; i++)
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
    for (i = 0; i < TS_MODULE_VOICES; i++)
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
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_env_bypass(&s->voice[i].env, s->bypass);
}

static const ts_module_t ts_module_desc = {
    TS_ABI_VERSION,
    (uint32_t)sizeof(ts_module_t),
    TS_MODULE_NAME,
    (uint8_t)TS_P_COUNT,
    (uint8_t)TS_MODULE_VOICES,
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
    ts_set_env_bypass_impl,
    ts_param_value_str /* the words WAVE uses, for a runtime host */
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
