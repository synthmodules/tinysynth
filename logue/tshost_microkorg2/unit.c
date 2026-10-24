/*
 * unit.c - microKORG2 oscillator unit that hosts a .synthmodule from /Programs.
 *
 * The microKORG2 half of tinysynth's file host.  It is an oscillator-slot
 * unit, so the runtime owns the envelope: eight voice lanes arrive in the
 * runtime context, this unit drives one module voice per lane, and the module
 * is told to bypass its own amplitude envelope.
 *
 * The shell is one UNIT knob and eight slots, two blanks on page 1 and the
 * module's parameters from page 2.  The module's name and its parameter ranges
 * come out of the file at init -- scan once, because the runtime caches the
 * readout pointers it is handed.
 *
 * Build: bash logue/build-microkorg2.sh
 * Output: bin/tshost.mk2unit
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <string.h>

#include "microkorg2_unit.h"
#include "tinysynth.h"
#include "ts_host.h"
#include "ts_readout.h"
#include "tshost_layout.h"

static int       s_ready;
static char      s_str[TH_NUM_PARAMS][TS_READOUT_LEN];
static ts_q15_t  s_scratch[TS_MAX_FRAMES];

static unit_runtime_osc_context_t *s_ctx;
static uint8_t   s_prev_trigger;
static int       s_last_selected = -1;

/* The SDK's unit.h declares this; the platform ABI copy this unit builds
 * against carries only the types, so it is declared where it is used. */
extern const unit_header_t unit_header;

/* microKORG2 pitch[] is a MIDI note number with the bend in the fraction. */
static uint32_t note_q16(float pitch) {
    if (pitch <= 0.0f) return 0u;
    if (pitch >= 127.0f) return 127u << 16;
    return (uint32_t)(pitch * 65536.0f + 0.5f);
}

/* ------------------------------------------------------------ lifecycle -- */

TS_UNIT_EXPORT int8_t unit_init(const unit_runtime_desc_t *desc) {
    if (!desc) return MK2_ERR_UNDEF;
    if (desc->target != unit_header.target) return MK2_ERR_TARGET;
    if (!MK2_API_COMPAT(desc->api)) return MK2_ERR_API;
    if (desc->samplerate != 48000u) return MK2_ERR_SAMPLERATE;
    if (desc->input_channels != 0u || desc->output_channels != 8u)
        return MK2_ERR_GEOMETRY;
    if (!desc->hooks.runtime_context) return MK2_ERR_UNDEF;
    if (desc->frames_per_buffer == 0u ||
        desc->frames_per_buffer > TS_MAX_FRAMES) return MK2_ERR_GEOMETRY;

    s_ctx = (unit_runtime_osc_context_t *)desc->hooks.runtime_context;

    ts_host_set_slot_max(TH_SLOT_MAX);
    ts_host_set_env_bypass(1);
    ts_host_set_samplerate(desc->samplerate);
    ts_host_set_dir(TH_PROGRAMS_DIR);

    ts_host_scan();
    ts_host_select(0);
    ts_host_slots_seed();

    s_prev_trigger = 0;
    s_last_selected = ts_host_selected();
    s_ready = 1;
    return MK2_ERR_NONE;
}

TS_UNIT_EXPORT void unit_teardown(void) {
    s_ready = 0;
    s_ctx = 0;
    ts_host_deselect();
}

TS_UNIT_EXPORT void unit_reset(void) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m) m->reset(ts_host_instance());
    s_prev_trigger = 0;
}

TS_UNIT_EXPORT void unit_resume(void) {}
TS_UNIT_EXPORT void unit_suspend(void) {}

/* ----------------------------------------------------------------- audio -- */

TS_UNIT_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    const ts_module_t *m;
    void *inst;
    uint32_t v;
    (void)in;

    if (!out) return;
    if (frames > TS_MAX_FRAMES) return;

    m = ts_host_module();
    inst = ts_host_instance();
    if (!s_ready || !m || !inst || !s_ctx) {
        memset(out, 0, frames * 4u * sizeof(out[0]));
        ts_host_end_replay();
        return;
    }

    /* A module change invalidates the gate state the old module was holding. */
    if (ts_host_selected() != s_last_selected) {
        s_prev_trigger = 0;
        s_last_selected = ts_host_selected();
    }

    ts_host_flush();

    for (v = 0; v < s_ctx->voiceLimit && v < m->max_voices &&
                v < TS_MAX_VOICES; v++) {
        uint8_t  bit = (uint8_t)(1u << v);
        uint8_t  on  = (s_ctx->trigger & bit) ? 1u : 0u;
        uint8_t  was = (s_prev_trigger & bit) ? 1u : 0u;
        uint32_t base, lane, n;

        if (on && !was) {
            int32_t note = (int32_t)(s_ctx->pitch[v] + 0.5f);
            if (note < 0) note = 0;
            if (note > 127) note = 127;
            m->voice_on(inst, (uint8_t)v, (uint8_t)note, 127);
        } else if (!on && was) {
            m->voice_off(inst, (uint8_t)v);
        }
        if (!on) continue;

        m->voice_pitch(inst, (uint8_t)v, note_q16(s_ctx->pitch[v]));
        m->render_voice(inst, (uint8_t)v, s_scratch, frames, 1);

        base = s_ctx->bufferOffset + ((v >> 2) * (frames << 2));
        lane = (s_ctx->voiceOffset + v) & 3u;
        for (n = 0; n < frames; n++) {
            uint32_t idx = base + n * s_ctx->outputStride + lane;
            out[idx] = (float)s_scratch[n] * (1.0f / 32768.0f);
        }
    }
    s_prev_trigger = s_ctx->trigger;

    ts_host_end_replay();
}

/* --------------------------------------------------------------- control -- */

TS_UNIT_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    if (!s_ready) return;
    if (id == TH_UNIT_PARAM) {
        ts_host_unit_set(value);
        return;
    }
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS)
        ts_host_slot_set((int)(id - TH_SLOT_FIRST), value);
}

TS_UNIT_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (id == TH_UNIT_PARAM) {
        int sel = ts_host_selected();
        return sel < 0 ? 0 : sel;
    }
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS)
        return ts_host_slot_get((int)(id - TH_SLOT_FIRST));
    return id < (uint8_t)unit_header.num_params
               ? unit_header.params[id].init
               : 0;
}

/* A slot is read at the position the unit is holding, not at the value the
 * panel passes: a slot counts the encoder's positions, so the encoder's
 * position and the value's position are not the same number (see
 * ts_host_slot_set), and the string has to name the value the module was
 * actually given. */
TS_UNIT_EXPORT const char *unit_get_param_str_value(uint8_t id, int32_t value) {
    if (id == TH_UNIT_PARAM) return ts_host_unit_readout(value);
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS) {
        int slot = (int)(id - TH_SLOT_FIRST);

        return ts_host_slot_readout(slot, ts_host_slot_get(slot),
                                    s_str[id], sizeof s_str[id]);
    }
    return 0;
}

TS_UNIT_EXPORT const uint8_t *unit_get_param_bmp_value(uint8_t id,
                                                       int32_t value) {
    (void)id;
    (void)value;
    return 0;
}

/* The runtime carries pitch and gate in the context; note events are
 * duplicates of what it already put there. */
TS_UNIT_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    (void)note;
    (void)velocity;
}

TS_UNIT_EXPORT void unit_note_off(uint8_t note) { (void)note; }

TS_UNIT_EXPORT void unit_gate_on(uint8_t velocity) { (void)velocity; }
TS_UNIT_EXPORT void unit_gate_off(void) {}

TS_UNIT_EXPORT void unit_all_note_off(void) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m) m->all_notes_off(ts_host_instance());
}

/* Bend is already folded into ctx.pitch[] by the host. */
TS_UNIT_EXPORT void unit_pitch_bend(uint16_t bend) { (void)bend; }

TS_UNIT_EXPORT void unit_channel_pressure(uint8_t pressure) {
    (void)pressure;
}

TS_UNIT_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    (void)note;
    (void)pressure;
}

TS_UNIT_EXPORT void unit_set_tempo(uint32_t tempo) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->set_tempo) m->set_tempo(ts_host_instance(), tempo);
}

TS_UNIT_EXPORT void unit_load_preset(uint8_t idx) { (void)idx; }
TS_UNIT_EXPORT uint8_t unit_get_preset_index(void) { return 0; }
TS_UNIT_EXPORT const char *unit_get_preset_name(uint8_t idx) {
    (void)idx;
    return 0;
}
