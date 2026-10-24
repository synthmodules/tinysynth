/*
 * modules/template/module.c - minimal working tinysynth module.
 *
 * One oscillator, fixed envelope, LEVEL.  Copy this directory (or run
 * tools/ts-new.sh) and replace the DSP between the voices and render.
 *
 * Rules that keep a module loadable everywhere:
 *   - no libc, no malloc, no float in the audio path;
 *   - do not divide by a runtime value (no libgcc helper on freestanding);
 *   - keep the instance inside TS_MAX_INSTANCE_BYTES;
 *   - append to ts_module_t, never reorder it.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_dsp.h"

static const ts_param_t ts_params[TS_P_COUNT] = {
    TS_MODULE_PARAMS(TS_ROW_ONE)
};

typedef struct {
    uint32_t phase;     /* Q0.32 */
    uint32_t inc;       /* Q0.32 */
    ts_env_t env;
    uint8_t  note;
    uint32_t age;
} ts_voice_t;

struct ts_module_inst {
    uint32_t    sr;
    ts_voice_t  voice[TS_MODULE_VOICES];
    uint8_t     param[TS_P_COUNT];
    ts_env_cfg_t env_cfg;
    int32_t     level;
    uint8_t     bypass;     /* host owns the amplitude envelope */
    uint8_t     last_note;
    uint32_t    counter;
};

typedef char ts_instance_fits[
    (sizeof(struct ts_module_inst) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

/* The template's envelope is not exposed as parameters. */
static void ts_recalc_env(struct ts_module_inst *s) {
    ts_env_config(&s->env_cfg, s->sr, 2, 30, 96, 20);
}

/* ------------------------------------------------------------------ params */

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || id >= TS_P_COUNT) return;
    value = ts_clamp(value, ts_params[id].min, ts_params[id].max);
    s->param[id] = (uint8_t)value;

    /* LEVEL is declared 0..127; 258 maps that onto Q15 exactly. */
    if (id == TS_P_LEVEL) s->level = value * 258;
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    return (s && id < TS_P_COUNT) ? s->param[id] : 0;
}

/* ------------------------------------------------------------------ voices */

static void ts_voice_start(struct ts_module_inst *s, uint8_t i,
                           uint8_t note) {
    ts_voice_t *v = &s->voice[i];
    if (note > 127) note = 127;
    v->phase = 0;
    v->inc   = ts_note_inc(note, s->sr);
    ts_env_start(&v->env, s->bypass);
    v->note = note;
    v->age  = ++s->counter;
    s->last_note = note;
}

static uint8_t ts_alloc_voice(struct ts_module_inst *s) {
    uint8_t  i, oldest = 0;
    uint32_t oldest_age = 0;

    for (i = 0; i < TS_MODULE_VOICES; i++) {
        if (s->voice[i].env.stage == TS_ENV_OFF) return i;
        if (i == 0 || s->voice[i].age < oldest_age) {
            oldest_age = s->voice[i].age;
            oldest = i;
        }
    }
    return oldest;
}

static int16_t ts_voice_sample(struct ts_module_inst *s, ts_voice_t *v) {
    int32_t y;

    if (v->env.stage == TS_ENV_OFF) return 0;

    v->phase += v->inc;
    y = ts_osc(s->param[TS_P_WAVE], v->phase);

    ts_env_tick(&v->env, &s->env_cfg, s->bypass);
    y = (y * ts_env_gain(&v->env)) >> 15;
    y = (y * s->level) >> 15;
    return (int16_t)ts_clamp(y, -32768, 32767);
}

/* ---------------------------------------------------------------- public API */

static int8_t ts_init_impl(void *self, const ts_desc_t *desc) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;

    if (!s || !desc) return -1;
    if (desc->samplerate < 8000u || desc->samplerate > 192000u) return -1;

    ts_zero(s, sizeof *s);
    s->sr = desc->samplerate;
    s->last_note = 60;
    ts_recalc_env(s);
    for (i = 0; i < TS_P_COUNT; i++)
        ts_set_param_impl(s, i, ts_params[i].init);
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_zero(&s->voice[i], sizeof s->voice[i]);
    s->counter   = 0;
    s->last_note = 60;
}

static void ts_render_impl(void *self, ts_q15_t *out, uint32_t frames) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint32_t f;
    uint8_t i;

    if (!s || !out) return;
    for (f = 0; f < frames; f++) {
        int32_t sum = 0;
        for (i = 0; i < TS_MODULE_VOICES; i++)
            sum += ts_voice_sample(s, &s->voice[i]);
        /* Fixed headroom; modules/tiny shows per-voice normalisation. */
        out[f] = (ts_q15_t)ts_clamp((sum * (32768 / TS_MODULE_VOICES)) >> 15,
                                    -32768, 32767);
    }
}

static void ts_render_voice_impl(void *self, uint8_t voice, ts_q15_t *out,
                                 uint32_t frames, uint32_t stride) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint32_t f;
    if (!s || !out || stride == 0u || voice >= TS_MODULE_VOICES) return;
    for (f = 0; f < frames; f++)
        out[f * stride] = ts_voice_sample(s, &s->voice[voice]);
}

static void ts_note_on_impl(void *self, uint8_t note, uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    (void)velocity;   /* the template has no velocity sensitivity */
    if (!s) return;
    ts_voice_start(s, ts_alloc_voice(s), note);
}

static void ts_note_off_impl(void *self, uint8_t note) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == note)
            ts_env_release(&s->voice[i].env, &s->env_cfg, s->bypass);
}

static void ts_all_notes_off_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_env_release(&s->voice[i].env, &s->env_cfg, s->bypass);
}

static void ts_voice_on_impl(void *self, uint8_t voice,
                             uint8_t note, uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    (void)velocity;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_voice_start(s, voice, note);
}

static void ts_voice_off_impl(void *self, uint8_t voice) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_env_release(&s->voice[voice].env, &s->env_cfg, s->bypass);
}

static void ts_voice_pitch_impl(void *self, uint8_t voice, uint32_t note_q16) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    ts_voice_t *v;
    uint32_t n, frac, a, b;
    if (!s || voice >= TS_MODULE_VOICES) return;
    if (note_q16 > (127u << 16)) note_q16 = 127u << 16;
    n    = note_q16 >> 16;
    frac = note_q16 & 0xFFFFu;
    /* Interpolate between the two neighbouring notes; control rate only. */
    a = ts_note_inc((uint8_t)n, s->sr);
    b = ts_note_inc((uint8_t)(n < 127u ? n + 1u : 127u), s->sr);
    v = &s->voice[voice];
    v->inc = a + (uint32_t)(((uint64_t)(b - a) * frac) >> 16);
}

static void ts_pitch_bend_impl(void *self, uint16_t bend) {
    (void)self; (void)bend;   /* the template ignores bend */
}

static void ts_gate_on_impl(void *self, uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    (void)velocity;
    if (!s) return;
    ts_voice_start(s, ts_alloc_voice(s), s->last_note);
}

static void ts_gate_off_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == s->last_note)
            ts_env_release(&s->voice[i].env, &s->env_cfg, s->bypass);
}

static void ts_noop_u8(void *self, uint8_t a) { (void)self; (void)a; }
static void ts_noop_u8_u8(void *self, uint8_t a, uint8_t b) {
    (void)self; (void)a; (void)b;
}
static void ts_noop_u32(void *self, uint32_t a) { (void)self; (void)a; }

static void ts_set_env_bypass_impl(void *self, uint8_t bypass) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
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
    (uint32_t)sizeof(struct ts_module_inst),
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
    ts_param_value_str, /* TS_PARAM_STR's words, for a runtime host */
    /* ports: no audio input, one mono bus from render(). */
    0u, 1u, NULL, 0u, NULL
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
