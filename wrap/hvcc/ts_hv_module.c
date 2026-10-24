/*
 * ts_hv_module.c - one ts_module_t around an hvcc-generated context.
 *
 * This is the whole hvcc engine as far as the wrappers are concerned.  They
 * ask ts_module() for the name, parameter table and voices exactly as they do
 * a hand-written module; the fact that the DSP is a Pure Data patch compiled
 * to C++ is behind this file.  A module supplies:
 *
 *   config.h    name, voices, TS_MODULE_PARAMS   (generated from @hv_param)
 *   hv_ids.h    TS_HV_NEW, receiver hashes, pool sizes
 *   hv/         hvcc's generated tree
 *
 * and the Makefile compiles this shim with the module's config.h.
 *
 * Voice model: one Heavy context per voice.  A Pd patch has no voice
 * allocator of its own, so the shim provides the one the ABI expects; a
 * one-voice module (the common case, and the only one that fits a v1
 * oscillator) is just the same code with TS_MODULE_VOICES 1.
 *
 * The arena and the scratch buffers are static because a .synthmodule is
 * loaded once and driven from one audio thread.  An hvcc module is therefore
 * single-instance: the host loader holds one, and the compiled units make
 * one.  That is a property of this engine, not of the ABI.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_dsp.h"

#include "ts_hv_arena.h"
#include "ts_hv_bridge.h"
#include "hv_ids.h"

static const ts_param_t ts_params[TS_P_COUNT] = {
    TS_MODULE_PARAMS(TS_ROW_ONE)
};

/* The receiver hash of each knob, in TS_MODULE_PARAMS order. */
static const uint32_t ts_hv_param_rx[TS_P_COUNT] = {
    TS_HV_PARAM_RXS
};

typedef struct {
    void       *hv;        /* HeavyContextInterface * */
    ts_env_t    env;
    uint32_t    pitch_q16; /* note number, Q16.16, bend folded in by sender */
    uint16_t    age;
    uint8_t     note;
    uint8_t     velocity;  /* last note-on, for a notein pitch update */
} ts_hv_voice_t;

struct ts_module_inst {
    uint32_t      sr;
    int16_t       param[TS_P_COUNT];
    uint16_t      dirty;
    uint16_t      bend;       /* 0..16383, 8192 centre */
    uint32_t      counter;
    uint8_t       bypass;
    uint8_t       last_note;
    ts_env_cfg_t  env_cfg;
    ts_hv_voice_t voice[TS_MODULE_VOICES];
};

typedef char ts_instance_fits[
    (sizeof(struct ts_module_inst) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

/* One arena for every voice: the module is single-instance. */
static unsigned char ts_hv_pool[
    (TS_MODULE_VOICES) * (TS_HV_POOL_BYTES)] __attribute__((aligned(8)));

static float ts_hv_scratch[TS_MAX_FRAMES];
static float ts_hv_mix[TS_MAX_FRAMES];

/* ------------------------------------------------------------------ helpers */

static uint8_t ts_hv_alloc_voice(struct ts_module_inst *s) {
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

#if defined(TS_HV_RX_TS_FREQ) || defined(TS_HV_RX_TS_NOTE)
static float ts_hv_note_hz(uint32_t note_q16, uint32_t sr) {
    uint32_t n, frac, a, b;
    float inc;

    if (note_q16 > (127u << 16)) note_q16 = 127u << 16;
    n = note_q16 >> 16;
    frac = note_q16 & 0xFFFFu;
    a = ts_note_inc((uint8_t)n, sr);
    b = ts_note_inc((uint8_t)(n < 127u ? n + 1u : 127u), sr);
    inc = (float)a + ((float)(b - a) * ((float)frac * (1.0f / 65536.0f)));
    /* inc is Q0.32 phase per sample at sr: Hz = inc * sr / 2^32. */
    return inc * ((float)sr * 2.32830644e-10f);
}
#endif

/* ------------------------------------------------------------------- events */

static void ts_hv_send_gate(struct ts_module_inst *s, uint8_t v, float on) {
#ifdef TS_HV_RX_TS_GATE
    ts_hv_send_float(s->voice[v].hv, TS_HV_RX_TS_GATE, on);
#else
    (void)s; (void)v; (void)on;
#endif
}

static void ts_hv_send_pitch(struct ts_module_inst *s, uint8_t v) {
    ts_hv_voice_t *vo = &s->voice[v];
    uint32_t q = vo->pitch_q16;
    int32_t  add, top = 127 << 16;
    float    bend;

    /* Bend spans +-2 semitones, as the drumlogue wrapper's does. */
    bend = ((float)s->bend - 8192.0f) * (2.0f / 8192.0f);
    add = (int32_t)(bend * 65536.0f);
    q = (uint32_t)ts_clamp((int32_t)q + add, 0, top);

#ifdef TS_HV_RX_TS_FREQ
    ts_hv_send_float(vo->hv, TS_HV_RX_TS_FREQ, ts_hv_note_hz(q, s->sr));
#endif
#ifdef TS_HV_RX_TS_NOTE
    ts_hv_send_float(vo->hv, TS_HV_RX_TS_NOTE,
                     (float)q * (1.0f / 65536.0f));
#endif
}

static void ts_hv_start_voice(struct ts_module_inst *s, uint8_t v,
                              uint8_t note, uint8_t velocity) {
    ts_hv_voice_t *vo = &s->voice[v];

    if (note > 127) note = 127;
    vo->note = note;
    vo->velocity = velocity;
    vo->pitch_q16 = (uint32_t)note << 16;
    vo->age = (uint16_t)++s->counter;
    ts_env_start(&vo->env, s->bypass);

#ifdef TS_HV_RX_TS_VEL
    ts_hv_send_float(vo->hv, TS_HV_RX_TS_VEL, (float)velocity);
#endif
    ts_hv_send_pitch(s, v);
#ifdef TS_HV_RX_TS_NOTEIN
    ts_hv_send_note(vo->hv, TS_HV_RX_TS_NOTEIN, (float)note, (float)velocity,
                    0.0f);
#endif
    ts_hv_send_gate(s, v, 1.0f);
    s->last_note = note;
}

static void ts_hv_stop_voice(struct ts_module_inst *s, uint8_t v) {
    ts_hv_voice_t *vo = &s->voice[v];

    ts_env_release(&vo->env, &s->env_cfg, s->bypass);
#ifdef TS_HV_RX_TS_NOTEIN
    /* Velocity 0 is the note-off of a Pd notein stream. */
    ts_hv_send_note(vo->hv, TS_HV_RX_TS_NOTEIN, (float)vo->note, 0.0f, 0.0f);
#endif
    ts_hv_send_gate(s, v, 0.0f);
}

/* --------------------------------------------------------------- parameters */

static int ts_hv_send_param(struct ts_module_inst *s, uint8_t v, uint8_t id) {
    return ts_hv_send_float(s->voice[v].hv, ts_hv_param_rx[id],
                            (float)s->param[id]);
}

/* Heavy's queue can refuse a value; keep the bit set and try again next
 * block rather than losing the turn. */
static void ts_hv_flush(struct ts_module_inst *s) {
    uint8_t id, v;

    if (!s->dirty) return;
    for (id = 0; id < TS_P_COUNT; id++) {
        if (!(s->dirty & (uint16_t)(1u << id))) continue;
        for (v = 0; v < TS_MODULE_VOICES; v++) {
            if (!ts_hv_send_param(s, v, id)) break;
        }
        if (v == TS_MODULE_VOICES) s->dirty &= (uint16_t)~(1u << id);
    }
}

static int ts_hv_setup(struct ts_module_inst *s) {
    uint8_t i;

    ts_hv_arena_bind(ts_hv_pool, (size_t)sizeof(ts_hv_pool));

    for (i = 0; i < TS_MODULE_VOICES; i++) {
        ts_hv_voice_t *vo = &s->voice[i];
        vo->hv = (void *)0;
        vo->note = 60;
        vo->pitch_q16 = 60u << 16;
        vo->age = 0;
        vo->env.level = 0;
        vo->env.step = 0;
        vo->env.stage = TS_ENV_OFF;
        vo->hv = ts_hv_new((double)s->sr, TS_HV_POOL_KB, TS_HV_INQ_KB, 0);
        if (!vo->hv || ts_hv_arena_failed()) return 0;
        /* The ABI has no audio input, and the shim's scratch is mono. */
        if (ts_hv_in_channels(vo->hv) != 0) return 0;
        if (ts_hv_out_channels(vo->hv) > 1) return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- public API */

static int8_t ts_init_impl(void *self, const ts_desc_t *desc) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;

    if (!s || !desc) return -1;
    if (desc->samplerate < 8000u || desc->samplerate > 192000u) return -1;

    ts_zero(s, sizeof *s);
    s->sr = desc->samplerate;
    s->bend = 8192;
    s->last_note = 60;
    ts_env_config(&s->env_cfg, s->sr, 2, 30, 100, 32);
    for (i = 0; i < TS_P_COUNT; i++) s->param[i] = ts_params[i].init;
    if (!ts_hv_setup(s)) return -1;

    s->dirty = (uint16_t)((1u << TS_P_COUNT) - 1u);
    ts_hv_flush(s);
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s) return;
    s->counter = 0;
    s->bend = 8192;
    s->last_note = 60;
    if (!ts_hv_setup(s)) return;
    s->dirty = (uint16_t)((1u << TS_P_COUNT) - 1u);
    ts_hv_flush(s);
}

/* Sum the active voices.  The envelope is applied per sample as the voices
 * are mixed, so a release that starts inside a block behaves. */
static void ts_render_impl(void *self, ts_q15_t *out, uint32_t frames) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t v;
    uint32_t f;

    if (!s || !out) return;
    if (frames > TS_MAX_FRAMES) frames = TS_MAX_FRAMES;
    ts_hv_flush(s);

    for (f = 0; f < frames; f++) ts_hv_mix[f] = 0.0f;

    for (v = 0; v < TS_MODULE_VOICES; v++) {
        ts_hv_voice_t *vo = &s->voice[v];
        if (vo->env.stage == TS_ENV_OFF) continue;
        ts_hv_process(vo->hv, ts_hv_scratch, (int)frames);
        for (f = 0; f < frames; f++) {
            float g = (float)ts_env_gain(&vo->env) * (1.0f / 32768.0f);
            ts_hv_mix[f] += ts_hv_scratch[f] * g;
            ts_env_tick(&vo->env, &s->env_cfg, s->bypass);
        }
    }

    for (f = 0; f < frames; f++) {
        float x = ts_hv_mix[f];
        int32_t q;
        if (!(x == x)) x = 0.0f;              /* NaN from a patch */
        if (x > 1.0f) x = 1.0f;
        else if (x < -1.0f) x = -1.0f;
        q = (int32_t)(x * 32767.0f);
        out[f] = (ts_q15_t)ts_clamp(q, -32768, 32767);
    }
}

static void ts_render_voice_impl(void *self, uint8_t voice, ts_q15_t *out,
                                 uint32_t frames, uint32_t stride) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    ts_hv_voice_t *vo;
    uint32_t f;

    if (!s || !out || stride == 0u || voice >= TS_MODULE_VOICES) return;
    if (frames > TS_MAX_FRAMES) frames = TS_MAX_FRAMES;
    vo = &s->voice[voice];
    ts_hv_flush(s);

    if (vo->env.stage == TS_ENV_OFF) {
        for (f = 0; f < frames; f++) out[f * stride] = 0;
        return;
    }

    ts_hv_process(vo->hv, ts_hv_scratch, (int)frames);
    for (f = 0; f < frames; f++) {
        float g = (float)ts_env_gain(&vo->env) * (1.0f / 32768.0f);
        float x = ts_hv_scratch[f] * g;
        int32_t q;
        if (!(x == x)) x = 0.0f;
        if (x > 1.0f) x = 1.0f;
        else if (x < -1.0f) x = -1.0f;
        q = (int32_t)(x * 32767.0f);
        out[f * stride] = (ts_q15_t)ts_clamp(q, -32768, 32767);
        ts_env_tick(&vo->env, &s->env_cfg, s->bypass);
    }
}

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || id >= TS_P_COUNT) return;
    value = ts_clamp(value, ts_params[id].min, ts_params[id].max);
    s->param[id] = (int16_t)value;
    s->dirty |= (uint16_t)(1u << id);
    ts_hv_flush(s);
#ifdef TS_HV_RX_TS_FREQ
    /* A patch may use ts_freq as a multiplier on the note pitch (a tune
     * knob).  Re-send the pitch so a turned knob is heard without retrigger;
     * this is the frequency receiver only, so no note is sent again. */
    {
        uint8_t v;
        for (v = 0; v < TS_MODULE_VOICES; v++)
            if (s->voice[v].env.stage != TS_ENV_OFF) ts_hv_send_pitch(s, v);
    }
#endif
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    return (s && id < TS_P_COUNT) ? s->param[id] : 0;
}

static void ts_note_on_impl(void *self, uint8_t note, uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s) return;
    ts_hv_start_voice(s, ts_hv_alloc_voice(s), note, velocity);
}

static void ts_note_off_impl(void *self, uint8_t note) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == note && s->voice[i].env.stage != TS_ENV_OFF)
            ts_hv_stop_voice(s, i);
}

static void ts_all_notes_off_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].env.stage != TS_ENV_OFF)
            ts_hv_stop_voice(s, i);
}

static void ts_voice_on_impl(void *self, uint8_t voice, uint8_t note,
                             uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_hv_start_voice(s, voice, note, velocity);
}

static void ts_voice_off_impl(void *self, uint8_t voice) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    ts_hv_stop_voice(s, voice);
}

static void ts_voice_pitch_impl(void *self, uint8_t voice, uint32_t note_q16) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s || voice >= TS_MODULE_VOICES) return;
    if (note_q16 > (127u << 16)) note_q16 = 127u << 16;
    s->voice[voice].pitch_q16 = note_q16;
    ts_hv_send_pitch(s, voice);
}

static void ts_pitch_bend_impl(void *self, uint16_t bend) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    s->bend = bend > 16383u ? 16383u : bend;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].env.stage != TS_ENV_OFF) ts_hv_send_pitch(s, i);
}

static void ts_channel_pressure_impl(void *self, uint8_t pressure) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
#ifdef TS_HV_RX_TS_PRESSURE
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_hv_send_float(s->voice[i].hv, TS_HV_RX_TS_PRESSURE,
                         (float)pressure);
#else
    (void)s; (void)pressure;
#endif
}

static void ts_aftertouch_impl(void *self, uint8_t note, uint8_t pressure) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
#ifdef TS_HV_RX_TS_AFTERTOUCH
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == note)
            ts_hv_send_float(s->voice[i].hv, TS_HV_RX_TS_AFTERTOUCH,
                             (float)pressure);
#else
    (void)s; (void)note; (void)pressure;
#endif
}

static void ts_gate_on_impl(void *self, uint8_t velocity) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    if (!s) return;
    ts_hv_start_voice(s, ts_hv_alloc_voice(s), s->last_note, velocity);
}

static void ts_gate_off_impl(void *self) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        if (s->voice[i].note == s->last_note &&
            s->voice[i].env.stage != TS_ENV_OFF)
            ts_hv_stop_voice(s, i);
}

static void ts_set_tempo_impl(void *self, uint32_t tempo) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
#ifdef TS_HV_RX_TS_TEMPO
    uint8_t i;
    if (!s) return;
    for (i = 0; i < TS_MODULE_VOICES; i++)
        ts_hv_send_float(s->voice[i].hv, TS_HV_RX_TS_TEMPO, (float)tempo);
#else
    (void)s; (void)tempo;
#endif
}

static void ts_set_env_bypass_impl(void *self, uint8_t bypass) {
    struct ts_module_inst *s = (struct ts_module_inst *)self;
    uint8_t i;
    if (!s) return;
    s->bypass = bypass ? 1u : 0u;
    for (i = 0; i < TS_MODULE_VOICES; i++) {
        ts_env_bypass(&s->voice[i].env, s->bypass);
#ifdef TS_HV_RX_TS_BYPASS
        ts_hv_send_float(s->voice[i].hv, TS_HV_RX_TS_BYPASS,
                         s->bypass ? 1.0f : 0.0f);
#endif
    }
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
    ts_channel_pressure_impl,
    ts_aftertouch_impl,
    ts_gate_on_impl,
    ts_gate_off_impl,
    ts_set_tempo_impl,
    ts_set_env_bypass_impl,
    ts_param_value_str,
    /* ports: no audio input, one mono bus from render(). */
    0u, 1u, NULL, 0u, NULL
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
