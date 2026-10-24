/*
 * wrap/nts1mk2/unit.c - NTS-1 mkII oscillator wrapper around any module.
 *
 * An NTS-1 mkII oscillator is one voice: the runtime hands a note, a pitch
 * that already contains glide and bend, and a mono output buffer.  This is the
 * fourth compiled wrapper beside drumlogue, microKORG2 and v1, and the closest
 * to v1 in what the device gives it:
 *
 *   - ten edit parameters, all published as strings so an enum shows its word
 *     ("Saw") and a number shows itself;
 *   - the first two are the A and B knobs, the rest live under the encoder;
 *   - the module's own envelope runs (set_env_bypass 0): the unit owns its
 *     envelope generators and the instrument does not add an amplitude EG on
 *     top;
 *   - pitch arrives every block in the runtime context and is published to
 *     every voice, so the device's glide and bend are heard on a held note.
 *     unit_pitch_bend() is therefore a no-op -- applying it as well would bend
 *     twice.
 *   - a sequencer gate arrives as note 0xFF, which cannot be a MIDI note, so
 *     it drives the module's gate hooks and a key release drives note_off().
 *
 * The output is float: the module's Q15 sample over 32768.  A multiply, not a
 * shift, and the SDK builds this file with hard-float and single-precision
 * constants.
 *
 * Build: make nts1mk2 MODULE=<name>
 * Output: bin/<name>.nts1mkiiunit
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_readout.h"
#include "nts1mk2_unit.h"

/* A synth module slot, not a chain node. This wrapper needs voices and
 * render(). An effect module would build a unit that never sounds. */
typedef char ts_wrapper_needs_generator[
    (TS_MODULE_VOICES >= 1) ? 1 : -1];

/* Ten parameters, each published with a string value.  The module's own type
 * stays in ts_module()'s table; here every row is k_unit_param_type_strings
 * because that is the only way the instrument asks for the words, and its
 * number formatter would otherwise print a WAVE index. */
#define TS_NTS1MK2_ROW_ONE(name, min, max, center, init, type)               \
    { (int16_t)(min), (int16_t)(max), (int16_t)(center), (int16_t)(init),    \
      (uint8_t)NTS1MK2_PTYPE_STRINGS, 0, 0, 0, {#name} },

#define TS_NTS1MK2_NAME_CHECK(name, ...)                                     \
    typedef char ts_nts1mk2_name_##name[                                     \
        (sizeof(#name) <= NTS1MK2_PARAM_NAME_LEN + 1) ? 1 : -1];
TS_MODULE_PARAMS(TS_NTS1MK2_NAME_CHECK)

typedef char ts_nts1mk2_count_check[
    (TS_PARAM_COUNT <= (int)NTS1MK2_MAX_PARAMS) ? 1 : -1];
typedef char ts_nts1mk2_module_name_check[
    (sizeof(TS_MODULE_NAME) <= NTS1MK2_NAME_LEN + 1) ? 1 : -1];

/* The developer id the v1 units in this tree carry; a unit id has to be
 * unique within it, so logue/build-nts1mk2.sh passes one derived from the
 * module name (UNIT_ID=<crc32>) unless it is given on the command line. */
#ifndef TS_NTS1MK2_DEV_ID
#define TS_NTS1MK2_DEV_ID 0x72727476u
#endif
#ifndef TS_NTS1MK2_UNIT_ID
#define TS_NTS1MK2_UNIT_ID 0x00000001u
#endif

static uint8_t                  s_mem[TS_MAX_INSTANCE_BYTES];
static ts_q15_t                 s_scratch[TS_MAX_FRAMES];
static const ts_module_t       *s_mod;
static void                    *s_inst;
static unit_runtime_osc_context_t *s_ctx;
static int                      s_ready;
static int16_t                  s_raw[TS_MAX_PARAMS];

/* One readout per parameter: the instrument may collect every string before
 * drawing any of them. */
static char s_str[TS_P_COUNT][TS_READOUT_LEN];

/* The runtime's pitch is the same note/fraction pair v1 uses: high byte note,
 * low byte how far between it and the next.  It becomes the ABI's Q16.16. */
static uint32_t ts_pitch_q16(uint16_t pitch) {
    return ((uint32_t)(pitch >> 8) << 16) | ((uint32_t)(pitch & 0xFFu) << 8);
}

/* ------------------------------------------------------------- metadata --- */

TS_NTS1MK2_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = NTS1MK2_TARGET_OSC,
    .api         = NTS1MK2_API_VERSION,
    .dev_id      = TS_NTS1MK2_DEV_ID,
    .unit_id     = TS_NTS1MK2_UNIT_ID,
    .version     = 0x00010000u,
    .name        = TS_MODULE_NAME,
    .reserved0   = 0,
    .reserved1   = 0,
    .num_params  = TS_PARAM_COUNT,
    .params = {
        TS_MODULE_PARAMS(TS_NTS1MK2_ROW_ONE)
        /* Remaining descriptors stay zero: a unit may expose ten of the
         * header's eleven slots. */
    }
};

/* ------------------------------------------------------------- lifecycle -- */

TS_NTS1MK2_EXPORT int8_t unit_init(const unit_runtime_desc_t *desc) {
    ts_desc_t d;
    uint8_t i;

    if (!desc) return NTS1MK2_ERR_UNDEF;
    if (desc->target != unit_header.target) return NTS1MK2_ERR_TARGET;
    if (!NTS1MK2_API_COMPAT(desc->api)) return NTS1MK2_ERR_API;
    if (desc->samplerate != 48000u) return NTS1MK2_ERR_SAMPLERATE;
    /* An oscillator is handed stereo input (which it may use) and one output
     * channel; this module has no audio input path. */
    if (desc->input_channels != 2u || desc->output_channels != 1u)
        return NTS1MK2_ERR_GEOMETRY;
    if (!desc->hooks.runtime_context) return NTS1MK2_ERR_UNDEF;

    s_mod = ts_module();
    if (!s_mod || !s_mod->init || !s_mod->render || !s_mod->set_param)
        return NTS1MK2_ERR_UNDEF;
    if (s_mod->instance_size > sizeof s_mem) return NTS1MK2_ERR_MEMORY;
    if (s_mod->num_params > TS_MAX_PARAMS) return NTS1MK2_ERR_UNDEF;

    s_ctx  = (unit_runtime_osc_context_t *)desc->hooks.runtime_context;
    s_inst = s_mem;
    d.samplerate      = desc->samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 0;
    d.output_channels = 1;

    if (s_mod->init(s_inst, &d) != 0) return NTS1MK2_ERR_MEMORY;

    /* Push every declared default: an unpushed parameter reads as NaN, and a
     * module whose default is not zero would come up silent.  s_raw keeps the
     * value the instrument asked for, which is what unit_get_param_value()
     * must return. */
    for (i = 0; i < s_mod->num_params; i++) {
        s_raw[i] = unit_header.params[i].init;
        s_mod->set_param(s_inst, i, s_mod->params[i].init);
    }

    /* The unit owns its envelope generators (the SDK's unit_reset() contract
     * says so); the instrument does not add an amplitude EG. */
    if (s_mod->set_env_bypass) s_mod->set_env_bypass(s_inst, 0);

    s_ready = 1;
    return NTS1MK2_ERR_NONE;
}

TS_NTS1MK2_EXPORT void unit_teardown(void) {
    s_ready = 0;
    s_inst  = 0;
    s_ctx   = 0;
}

TS_NTS1MK2_EXPORT void unit_reset(void) {
    if (!s_ready) return;
    if (s_mod->reset) s_mod->reset(s_inst);
}

TS_NTS1MK2_EXPORT void unit_resume(void) {}
TS_NTS1MK2_EXPORT void unit_suspend(void) {}

/* ----------------------------------------------------------------- audio -- */

TS_NTS1MK2_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    uint32_t left;

    (void)in;
    if (!out) return;

    if (!s_ready) {
        uint32_t i;
        for (i = 0; i < frames; i++) out[i] = 0.0f;
        return;
    }

    /* Pitch first, every block: glide, bend and vibrato are in this number and
     * nowhere else.  A voice that is not sounding only gets a new increment;
     * the one that is follows the pitch the instrument is asking for. */
    if (s_mod->voice_pitch) {
        uint32_t q16 = ts_pitch_q16(s_ctx->pitch);
        uint8_t  v, voices = s_mod->max_voices;
        if (voices > TS_MAX_VOICES) voices = (uint8_t)TS_MAX_VOICES;
        for (v = 0; v < voices; v++)
            s_mod->voice_pitch(s_inst, v, q16);
    }

    /* The runtime's block may be longer than the module promised; render it in
     * pieces, the way the v1 wrapper does. */
    for (left = frames; left != 0u; ) {
        uint32_t n = left > TS_MAX_FRAMES ? TS_MAX_FRAMES : left;
        uint32_t i;

        s_mod->render(s_inst, s_scratch, n);
        for (i = 0; i < n; i++)
            *out++ = (float)s_scratch[i] * (1.0f / 32768.0f);
        left -= n;
    }
}

/* --------------------------------------------------------------- control -- */

TS_NTS1MK2_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    const unit_param_t *p;

    if (!s_ready || id >= s_mod->num_params) return;
    p = &unit_header.params[id];
    if (value < p->min) value = p->min;
    if (value > p->max) value = p->max;
    s_raw[id] = (int16_t)value;
    s_mod->set_param(s_inst, id, value);
}

TS_NTS1MK2_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (s_ready && id < s_mod->num_params) return s_raw[id];
    return id < (uint8_t)TS_PARAM_COUNT ? unit_header.params[id].init : 0;
}

/* The knob's name is already in the header row the panel draws; this string is
 * the value alone.  A module's TS_PARAM_STR() supplies the word for an enum
 * value; anything else is written in decimal. */
TS_NTS1MK2_EXPORT const char *unit_get_param_str_value(uint8_t id, int32_t value) {
    const unit_param_t *p;

    if (id >= (uint8_t)TS_P_COUNT) return 0;
    p = &unit_header.params[id];
    if (value < p->min) value = p->min;
    if (value > p->max) value = p->max;
    return ts_value_str(s_str[id], sizeof s_str[id], value,
                        TS_PARAM_STR(id, value));
}

TS_NTS1MK2_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    if (!s_ready) return;
    /* 0xFF is the runtime's "no note number" gate marker: the sequencer is
     * gated and the module's own last note is what should sound. */
    if (note == 0xFFu) {
        if (s_mod->gate_on) s_mod->gate_on(s_inst, velocity);
        return;
    }
    if (note > 127u) note = 127u;
    if (velocity > 127u) velocity = 127u;
    if (s_mod->note_on) s_mod->note_on(s_inst, note, velocity);
}

TS_NTS1MK2_EXPORT void unit_note_off(uint8_t note) {
    if (!s_ready) return;
    if (note == 0xFFu) {
        if (s_mod->gate_off) s_mod->gate_off(s_inst);
        return;
    }
    if (note > 127u) note = 127u;
    if (s_mod->note_off) s_mod->note_off(s_inst, note);
}

TS_NTS1MK2_EXPORT void unit_all_note_off(void) {
    if (s_ready && s_mod->all_notes_off) s_mod->all_notes_off(s_inst);
}

/* Bend is already folded into the context's pitch, which every block publishes;
 * applying it here as well would bend twice. */
TS_NTS1MK2_EXPORT void unit_pitch_bend(uint16_t bend) { (void)bend; }

TS_NTS1MK2_EXPORT void unit_channel_pressure(uint8_t pressure) {
    if (s_ready && s_mod->channel_pressure)
        s_mod->channel_pressure(s_inst, pressure);
}

TS_NTS1MK2_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    if (!s_ready || !s_mod->aftertouch) return;
    if (note > 127u) note = 127u;
    if (pressure > 127u) pressure = 127u;
    s_mod->aftertouch(s_inst, note, pressure);
}

/* The runtime's tempo is UQ16.16, which is the form the ABI passes through. */
TS_NTS1MK2_EXPORT void unit_set_tempo(uint32_t tempo) {
    if (s_ready && s_mod->set_tempo) s_mod->set_tempo(s_inst, tempo);
}

/* The 4PPQN clock is an SDK callback with no counterpart in ts_module_t; the
 * unit answers it so the loader finds every entry point, and does nothing. */
TS_NTS1MK2_EXPORT void unit_tempo_4ppqn_tick(uint32_t counter) {
    (void)counter;
}
