/*
 * wrap/drumlogue/unit.c - drumlogue synth wrapper around the tinysynth core.
 *
 * Build: make drumlogue
 * Output: tiny.drmlgunit (32-bit armhf, no libc dependency).
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "drumlogue_unit.h"

static uint8_t            s_mem[TS_MAX_INSTANCE_BYTES];
static const ts_module_t *s_mod;
static void              *s_inst;
static int                s_ready;

static ts_q15_t s_scratch[TS_MAX_FRAMES];

/* ------------------------------------------------------------- metadata --- */

TS_UNIT_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = DL_TARGET_SYNTH,
    .api         = DL_API_VERSION,
    .dev_id      = 0x0000u,
    .unit_id     = 0x0001u,
    .version     = 0x00010000u,
    .name        = "Tiny",
    .num_presets = 0,
    .num_params  = 9,
    .params = {
        { 0,   3,   0,   0, DL_PTYPE_ENUM, 0, 0, 0, {"WAVE"}    },
        { 0, 127,  64,  96, DL_PTYPE_NONE, 0, 0, 0, {"CUTOFF"}  },
        { 0, 127,   0,   0, DL_PTYPE_NONE, 0, 0, 0, {"RESON"}   },
        { 0, 127,   0,   8, DL_PTYPE_NONE, 0, 0, 0, {"ATTACK"}  },
        { 0, 127,   0,  40, DL_PTYPE_NONE, 0, 0, 0, {"DECAY"}   },
        { 0, 127,   0, 100, DL_PTYPE_NONE, 0, 0, 0, {"SUSTAIN"} },
        { 0, 127,   0,  32, DL_PTYPE_NONE, 0, 0, 0, {"RELEASE"} },
        { 0, 127,   0,   0, DL_PTYPE_NONE, 0, 0, 0, {"DRIVE"}   },
        { 0, 127,   0, 100, DL_PTYPE_NONE, 0, 0, 0, {"LEVEL"}   },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} },
        { 0, 0, 0, 0, DL_PTYPE_NONE, 0, 0, 0, {""} }
    }
};

/* -------------------------------------------------------------- lifecycle - */

TS_UNIT_EXPORT int8_t unit_init(const unit_runtime_desc_t *desc) {
    ts_desc_t d;
    uint8_t i;

    if (!desc) return DL_ERR_UNDEF;
    if (desc->target != unit_header.target) return DL_ERR_TARGET;
    if (!DL_API_COMPAT(desc->api)) return DL_ERR_API;
    if (desc->samplerate != 48000u) return DL_ERR_SAMPLERATE;
    if (desc->output_channels != 2u) return DL_ERR_GEOMETRY;

    s_mod = ts_module();
    if (!s_mod || !s_mod->init || !s_mod->render) return DL_ERR_UNDEF;
    if (s_mod->instance_size > sizeof(s_mem)) return DL_ERR_MEMORY;
    if (s_mod->num_params > DL_MAX_PARAMS) return DL_ERR_UNDEF;

    s_inst = s_mem;
    d.samplerate      = desc->samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = desc->input_channels;
    d.output_channels = desc->output_channels;

    if (s_mod->init(s_inst, &d) != 0) return DL_ERR_MEMORY;
    for (i = 0; i < s_mod->num_params; i++)
        s_mod->set_param(s_inst, i, unit_header.params[i].init);
    s_mod->set_env_bypass(s_inst, 0);
    s_ready = 1;
    return DL_ERR_NONE;
}

TS_UNIT_EXPORT void unit_teardown(void) {
    s_ready = 0;
    s_inst  = 0;
}

TS_UNIT_EXPORT void unit_reset(void) {
    if (s_ready) s_mod->reset(s_inst);
}

TS_UNIT_EXPORT void unit_resume(void) {}
TS_UNIT_EXPORT void unit_suspend(void) {}

/* ------------------------------------------------------------------ audio - */

TS_UNIT_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    uint32_t n;
    (void)in;

    if (!out) return;
    if (!s_ready) {
        for (n = 0; n < frames * 2u; n++) out[n] = 0.0f;
        return;
    }

    while (frames) {
        uint32_t i;
        n = frames > TS_MAX_FRAMES ? TS_MAX_FRAMES : frames;
        s_mod->render(s_inst, s_scratch, n);
        for (i = 0; i < n; i++) {
            float v = (float)s_scratch[i] * (1.0f / 32768.0f);
            out[i * 2u]      = v;
            out[i * 2u + 1u] = v;
        }
        out += n * 2u;
        frames -= n;
    }
}

/* ---------------------------------------------------------------- control - */

TS_UNIT_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    if (s_ready && id < s_mod->num_params)
        s_mod->set_param(s_inst, id, value);
}

TS_UNIT_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (s_ready && id < s_mod->num_params)
        return s_mod->get_param(s_inst, id);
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

TS_UNIT_EXPORT void unit_set_tempo(uint32_t tempo) {
    if (s_ready) s_mod->set_tempo(s_inst, tempo);
}

TS_UNIT_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    if (s_ready) s_mod->note_on(s_inst, note, velocity);
}

TS_UNIT_EXPORT void unit_note_off(uint8_t note) {
    if (s_ready) s_mod->note_off(s_inst, note);
}

TS_UNIT_EXPORT void unit_gate_on(uint8_t velocity) {
    if (s_ready) s_mod->gate_on(s_inst, velocity);
}

TS_UNIT_EXPORT void unit_gate_off(void) {
    if (s_ready) s_mod->gate_off(s_inst);
}

TS_UNIT_EXPORT void unit_all_note_off(void) {
    if (s_ready) s_mod->all_notes_off(s_inst);
}

TS_UNIT_EXPORT void unit_pitch_bend(uint16_t bend) {
    if (s_ready) s_mod->pitch_bend(s_inst, bend);
}

TS_UNIT_EXPORT void unit_channel_pressure(uint8_t pressure) {
    if (s_ready) s_mod->channel_pressure(s_inst, pressure);
}

TS_UNIT_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    if (s_ready) s_mod->aftertouch(s_inst, note, pressure);
}

TS_UNIT_EXPORT void unit_load_preset(uint8_t idx) { (void)idx; }
TS_UNIT_EXPORT uint8_t unit_get_preset_index(void) { return 0; }
TS_UNIT_EXPORT const char *unit_get_preset_name(uint8_t idx) {
    (void)idx;
    return 0;
}
