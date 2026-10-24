/*
 * wrap/microkorg2/unit.c - microKORG2 oscillator-slot wrapper.
 *
 * A microKORG2 oscillator does not own voices or an envelope: the runtime
 * hands eight voice lanes plus a context with pitch and trigger bits.  This
 * wrapper drives one tinysynth voice per lane and bypasses the core envelope.
 *
 * Build: make mk2
 * Output: tiny.mk2unit
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "microkorg2_unit.h"

static uint8_t                 s_mem[TS_MAX_INSTANCE_BYTES];
static const ts_module_t      *s_mod;
static void                   *s_inst;
static unit_runtime_osc_context_t *s_ctx;
static uint8_t                 s_prev_trigger;
static int                     s_ready;
static int16_t                 s_raw[TS_MAX_PARAMS];

static ts_q15_t s_scratch[TS_MAX_FRAMES];

/* 0..1000 (host units) -> 0..127 (core). */
static int32_t ts_scale(int32_t v) {
    return (v * 127 + 500) / 1000;
}

/* microKORG2 pitch[] is a MIDI note number, with the bend in the fraction. */
static uint32_t ts_note_q16(float pitch) {
    if (pitch <= 0.0f) return 0u;
    if (pitch >= 127.0f) return 127u << 16;
    return (uint32_t)(pitch * 65536.0f + 0.5f);
}

/* ------------------------------------------------------------- metadata --- */

TS_UNIT_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = MK2_TARGET_OSC,
    .api         = MK2_API_VERSION,
    .dev_id      = 0x0000u,
    .unit_id     = 0x0001u,
    .version     = 0x00010000u,
    .name        = "Tiny",
    .num_presets = 0,
    .num_params  = 9,
    .params = {
        { 0,    3,   0,   0, MK2_PTYPE_ENUM, 0, 0, 0, {"WAVE"}    },
        { 0, 1000, 500, 756, MK2_PTYPE_NONE, 0, 0, 0, {"CUTOFF"}  },
        { 0, 1000,   0,   0, MK2_PTYPE_NONE, 0, 0, 0, {"RESON"}   },
        { 0, 1000,   0,  63, MK2_PTYPE_NONE, 0, 0, 0, {"ATTACK"}  },
        { 0, 1000,   0, 315, MK2_PTYPE_NONE, 0, 0, 0, {"DECAY"}   },
        { 0, 1000,   0, 787, MK2_PTYPE_NONE, 0, 0, 0, {"SUSTAIN"} },
        { 0, 1000,   0, 252, MK2_PTYPE_NONE, 0, 0, 0, {"RELEASE"} },
        { 0, 1000,   0,   0, MK2_PTYPE_NONE, 0, 0, 0, {"DRIVE"}   },
        { 0, 1000,   0, 787, MK2_PTYPE_NONE, 0, 0, 0, {"LEVEL"}   },
        { 0, 0, 0, 0, MK2_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, MK2_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, MK2_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, MK2_PTYPE_NONE, 0, 0, 0, {""} }
    }
};

/* ------------------------------------------------------------- lifecycle -- */

TS_UNIT_EXPORT int8_t unit_init(const unit_runtime_desc_t *desc) {
    ts_desc_t d;
    uint8_t i;

    if (!desc) return MK2_ERR_UNDEF;
    if (desc->target != unit_header.target) return MK2_ERR_TARGET;
    if (!MK2_API_COMPAT(desc->api)) return MK2_ERR_API;
    if (desc->samplerate != 48000u) return MK2_ERR_SAMPLERATE;
    if (desc->input_channels != 0u || desc->output_channels != 8u)
        return MK2_ERR_GEOMETRY;
    if (!desc->hooks.runtime_context) return MK2_ERR_UNDEF;
    if (desc->frames_per_buffer == 0u ||
        desc->frames_per_buffer > TS_MAX_FRAMES) return MK2_ERR_GEOMETRY;

    s_mod = ts_module();
    if (!s_mod || !s_mod->init || !s_mod->render_voice) return MK2_ERR_UNDEF;
    if (s_mod->instance_size > sizeof(s_mem)) return MK2_ERR_MEMORY;
    if (s_mod->num_params > TS_MAX_PARAMS) return MK2_ERR_UNDEF;

    s_ctx  = (unit_runtime_osc_context_t *)desc->hooks.runtime_context;
    s_inst = s_mem;
    d.samplerate      = desc->samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = desc->input_channels;
    d.output_channels = desc->output_channels;

    if (s_mod->init(s_inst, &d) != 0) return MK2_ERR_MEMORY;
    for (i = 0; i < s_mod->num_params; i++) {
        s_raw[i] = unit_header.params[i].init;
        s_mod->set_param(s_inst, i, i == 0 ? s_raw[i] : ts_scale(s_raw[i]));
    }
    s_mod->set_env_bypass(s_inst, 1);
    s_prev_trigger = 0;
    s_ready = 1;
    return MK2_ERR_NONE;
}

TS_UNIT_EXPORT void unit_teardown(void) {
    s_ready = 0;
    s_inst  = 0;
    s_ctx   = 0;
}

TS_UNIT_EXPORT void unit_reset(void) {
    if (!s_ready) return;
    s_mod->reset(s_inst);
    s_prev_trigger = 0;
}

TS_UNIT_EXPORT void unit_resume(void) {}
TS_UNIT_EXPORT void unit_suspend(void) {}

/* ----------------------------------------------------------------- audio -- */

TS_UNIT_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    uint32_t v;
    (void)in;

    if (!s_ready || !out || !s_ctx) return;
    if (frames > TS_MAX_FRAMES) return;

    for (v = 0; v < s_ctx->voiceLimit && v < TS_MAX_VOICES; v++) {
        uint8_t  bit  = (uint8_t)(1u << v);
        uint8_t  on   = (s_ctx->trigger & bit) ? 1u : 0u;
        uint8_t  was  = (s_prev_trigger & bit) ? 1u : 0u;
        uint32_t base, lane, n;

        if (on && !was) {
            int32_t note = (int32_t)(s_ctx->pitch[v] + 0.5f);
            if (note < 0) note = 0;
            if (note > 127) note = 127;
            s_mod->voice_on(s_inst, (uint8_t)v, (uint8_t)note, 127);
        } else if (!on && was) {
            s_mod->voice_off(s_inst, (uint8_t)v);
        }
        if (!on) continue;

        s_mod->voice_pitch(s_inst, (uint8_t)v, ts_note_q16(s_ctx->pitch[v]));
        s_mod->render_voice(s_inst, (uint8_t)v, s_scratch, frames, 1);

        base = s_ctx->bufferOffset + ((v >> 2) * (frames << 2));
        lane = (s_ctx->voiceOffset + v) & 3u;
        for (n = 0; n < frames; n++) {
            uint32_t idx = base + n * s_ctx->outputStride + lane;
            out[idx] = (float)s_scratch[n] * (1.0f / 32768.0f);
        }
    }
    s_prev_trigger = s_ctx->trigger;
}

/* --------------------------------------------------------------- control -- */

TS_UNIT_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    const unit_param_t *p;
    if (!s_ready || id >= s_mod->num_params) return;
    p = &unit_header.params[id];
    if (value < p->min) value = p->min;
    if (value > p->max) value = p->max;
    s_raw[id] = (int16_t)value;
    s_mod->set_param(s_inst, id, id == 0 ? value : ts_scale(value));
}

TS_UNIT_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (s_ready && id < s_mod->num_params) return s_raw[id];
    return id < (uint8_t)unit_header.num_params ? unit_header.params[id].init : 0;
}

TS_UNIT_EXPORT const char *unit_get_param_str_value(uint8_t id, int32_t value) {
    static const char *const waves[4] = {"Saw", "Square", "Tri", "Sine"};
    if (id == 0 && value >= 0 && value < 4) return waves[value];
    return 0;
}

TS_UNIT_EXPORT const uint8_t *unit_get_param_bmp_value(uint8_t id, int32_t value) {
    (void)id; (void)value;
    return 0;
}

/* The runtime carries pitch and gate in the context; note events are duplicates. */
TS_UNIT_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    (void)note; (void)velocity;
}
TS_UNIT_EXPORT void unit_note_off(uint8_t note) { (void)note; }

TS_UNIT_EXPORT void unit_gate_on(uint8_t velocity) { (void)velocity; }
TS_UNIT_EXPORT void unit_gate_off(void) {}

TS_UNIT_EXPORT void unit_all_note_off(void) {
    if (s_ready) s_mod->all_notes_off(s_inst);
}

/* Bend is already folded into ctx.pitch[] by the host. */
TS_UNIT_EXPORT void unit_pitch_bend(uint16_t bend) { (void)bend; }

TS_UNIT_EXPORT void unit_channel_pressure(uint8_t pressure) { (void)pressure; }
TS_UNIT_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    (void)note; (void)pressure;
}

TS_UNIT_EXPORT void unit_set_tempo(uint32_t tempo) { (void)tempo; }

TS_UNIT_EXPORT void unit_load_preset(uint8_t idx) { (void)idx; }
TS_UNIT_EXPORT uint8_t unit_get_preset_index(void) { return 0; }
TS_UNIT_EXPORT const char *unit_get_preset_name(uint8_t idx) {
    (void)idx;
    return 0;
}
