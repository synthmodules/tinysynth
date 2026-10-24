/*
 * wrap/microkorg2/unit.c - microKORG2 oscillator-slot wrapper for any module.
 *
 * A microKORG2 oscillator does not own voices or an envelope: the runtime
 * hands eight voice lanes plus a context with pitch and trigger bits.  This
 * wrapper drives one tinysynth voice per lane and bypasses the core envelope.
 *
 * The parameter table comes from the module's config.h.  When
 * TS_MK2_SCALE_1000 is set, non-enum parameters are published on the
 * microKORG2's 0..1000 knob scale and scaled back for the core.
 *
 * Build: make mk2 MODULE=<name>
 * Output: build/armhf/<name>.mk2unit
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_readout.h"
#include "microkorg2_unit.h"

/* A synth module slot, not a chain node. This wrapper needs voices and
 * render(). An effect module would build a unit that never sounds. */
typedef char ts_wrapper_needs_generator[
    (TS_MODULE_VOICES >= 1) ? 1 : -1];

#if TS_MK2_SCALE_1000
/* Rounded, so a default round-trips through ts_core_value() unchanged. */
#define TS_MK2_PUBLISH(v, lo, hi, type) \
    (((uint8_t)(type) == (uint8_t)TS_PTYPE_ENUM) ? (v) : \
     ((int32_t)(lo) + \
      (((int32_t)(v) - (int32_t)(lo)) * 1000 + ((hi) - (lo)) / 2) \
      / ((hi) - (lo))))
#else
#define TS_MK2_PUBLISH(v, lo, hi, type) (v)
#endif

/* Names are 8 characters and the unit name 8 in the microKORG2 ABI.
 *
 * `type` still decides whether a value is published on the 0..1000 scale, but
 * the declared type is strings for every parameter: the microKORG2 only calls
 * unit_get_param_str_value() for a strings parameter, and any other type it
 * formats itself -- which would show a number and never the name.  The
 * module's own type stays in ts_module()'s table. */
#define TS_MK2_ROW_ONE(name, min, max, center, init, type) \
    { (int16_t)TS_MK2_PUBLISH(min, min, max, type), \
      (int16_t)TS_MK2_PUBLISH(max, min, max, type), \
      (int16_t)TS_MK2_PUBLISH(center, min, max, type), \
      (int16_t)TS_MK2_PUBLISH(init, min, max, type), \
      (uint8_t)MK2_PTYPE_STRINGS, 0, 0, 0, {#name} },

#define TS_MK2_NAME_CHECK(name, ...) \
    typedef char ts_mk2_name_##name[ \
        (sizeof(#name) <= MK2_PARAM_NAME_LEN + 1) ? 1 : -1];
TS_MODULE_PARAMS(TS_MK2_NAME_CHECK)

typedef char ts_mk2_count_check[
    (TS_PARAM_COUNT <= (int)MK2_MAX_PARAMS) ? 1 : -1];
typedef char ts_mk2_module_name_check[
    (sizeof(TS_MODULE_NAME) <= MK2_NAME_LEN + 1) ? 1 : -1];
typedef char ts_mk2_voice_check[
    (TS_MODULE_VOICES <= (int)MK2_MAX_VOICES) ? 1 : -1];

static uint8_t                 s_mem[TS_MAX_INSTANCE_BYTES];
static const ts_module_t      *s_mod;
static void                   *s_inst;
static unit_runtime_osc_context_t *s_ctx;
static uint8_t                 s_prev_trigger;
static int                     s_ready;
static int16_t                 s_raw[TS_MAX_PARAMS];

static ts_q15_t s_scratch[TS_MAX_FRAMES];

/* One readout per parameter: a panel collects every string before drawing. */
static char s_str[TS_P_COUNT][TS_READOUT_LEN];

/* microKORG2 pitch[] is a MIDI note number, with the bend in the fraction. */
static uint32_t ts_note_q16(float pitch) {
    if (pitch <= 0.0f) return 0u;
    if (pitch >= 127.0f) return 127u << 16;
    return (uint32_t)(pitch * 65536.0f + 0.5f);
}

/* Published value -> the module's native range.  Enums are published as-is.
 *
 * The descriptor is passed in rather than read from the loaded instance: a
 * panel asks every parameter for its text as it draws, and rgkphost's FX
 * slots are read out at scan time so the text cannot change under a player.
 * Taking it from ts_module() gives the same answer before unit_init has run. */
static int32_t ts_core_value(const ts_param_t *p, int32_t value) {
#if TS_MK2_SCALE_1000
    if (p->type != (uint8_t)TS_PTYPE_ENUM) {
        int32_t range = (int32_t)p->max - (int32_t)p->min;
        value = (int32_t)p->min + (value * range + 500) / 1000;
    }
#endif
    if (value < p->min) value = p->min;
    if (value > p->max) value = p->max;
    return value;
}

/* ------------------------------------------------------------- metadata --- */

TS_UNIT_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = MK2_TARGET_OSC,
    .api         = MK2_API_VERSION,
    .dev_id      = 0x0000u,
    .unit_id     = 0x0001u,
    .version     = 0x00010000u,
    .name        = TS_MODULE_NAME,
    .num_presets = 0,
    .num_params  = TS_PARAM_COUNT,
    .params = {
        TS_MODULE_PARAMS(TS_MK2_ROW_ONE)
        /* Remaining slots stay zero: not every unit uses all 13. */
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
    /* Push the module's own defaults; s_raw keeps the published values. */
    for (i = 0; i < s_mod->num_params; i++) {
        s_raw[i] = unit_header.params[i].init;
        s_mod->set_param(s_inst, i, s_mod->params[i].init);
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

    for (v = 0; v < s_ctx->voiceLimit && v < TS_MODULE_VOICES; v++) {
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
    s_mod->set_param(s_inst, id, ts_core_value(&s_mod->params[id], value));
}

TS_UNIT_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (s_ready && id < s_mod->num_params) return s_raw[id];
    return id < (uint8_t)unit_header.num_params ? unit_header.params[id].init : 0;
}

/* The string replaces the value; the name is already in the header row, which
 * this wrapper generated from the module's config.h, and the panel draws it
 * beside the knob.  Prefixing it here printed it twice and squeezed the
 * value.  The value shown is the module's own, not the published 0..1000
 * knob position. */
TS_UNIT_EXPORT const char *unit_get_param_str_value(uint8_t id, int32_t value) {
    const ts_module_t *m = ts_module();
    int32_t native = value;

    if (id >= (uint8_t)TS_P_COUNT) return 0;
    if (m && id < m->num_params) native = ts_core_value(&m->params[id], value);
    return ts_value_str(s_str[id], sizeof s_str[id], native,
                        TS_PARAM_STR(id, native));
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
