/*
 * wrap/v1/unit.c - logue SDK v1 oscillator wrapper around any tinysynth module.
 *
 * The NTS-1 mkI, the prologue and the minilogue xd all load an oscillator the
 * same way: a 64-byte hook table of function pointers in .hooks, the seven
 * entry points below, and a payload linked into 32K at 0x20000000.  Those
 * three platform directories differ only in the id the table carries and in
 * the package extension, so this one wrapper is built three times against
 * them; see logue/v1/Makefile and logue/build-v1.sh.
 *
 * It is the third wrapper beside wrap/drumlogue and wrap/microkorg2, and it is
 * the one with the least host underneath it:
 *
 *   - six edit parameters, not twenty-four, so a module's seventh onward keeps
 *     its declared defaults (ts_v1.h);
 *   - no velocity: v1 gives a user oscillator the note and nothing else, so
 *     every note is 127;
 *   - no tempo, no aftertouch, no gates;
 *   - and the pitch arrives on every block rather than once per note, which is
 *     where a glide, a bend or a vibrato lives.  It is published to the
 *     module's voices every block, not just at note-on (cycle_pitch).
 *
 * The output is Q31: the module's Q15 sample times 65536.  A multiply, not a
 * left shift -- shifting a negative int32 left is undefined behaviour, and
 * this is the audio path.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_v1.h"
#include "userosc.h"

/* A synth module slot, not a chain node. This wrapper needs voices and
 * render(). An effect module would build a unit that never sounds. */
typedef char ts_wrapper_needs_generator[
    (TS_MODULE_VOICES >= 1) ? 1 : -1];

static uint8_t            s_mem[TS_MAX_INSTANCE_BYTES];
static ts_q15_t           s_scratch[TS_MAX_FRAMES];
static const ts_module_t *s_mod;
static void              *s_inst;
static int                s_ready;

/* The v1 pitch is a note with a fractional part: the high byte is the note,
 * the low byte 0..255 is how far between it and the next the pitch sits.  It
 * comes with every block rather than once per note, so the device's glide,
 * bend and vibrato are in this number and nowhere else -- a wrapper that only
 * looked at note-on would play every note at concert pitch and never move.
 *
 * It is published to every voice: a voice that is not sounding only gets a new
 * increment, and the one that is follows the pitch the device is asking for. */
static void cycle_pitch(const user_osc_param_t *params) {
    uint32_t q16;
    uint8_t v, voices;

    if (s_mod->voice_pitch == NULL) return;
    q16 = ((uint32_t)(params->pitch >> 8) << 16) |
          ((uint32_t)(params->pitch & 0xFFu) << 8);
    voices = s_mod->max_voices;
    if (voices > TS_MAX_VOICES) voices = (uint8_t)TS_MAX_VOICES;
    for (v = 0; v < voices; v++)
        s_mod->voice_pitch(s_inst, v, q16);
}

/* ------------------------------------------------------------- entry points */

void OSC_INIT(uint32_t platform, uint32_t api) {
    ts_desc_t d;
    uint8_t i;

    (void)platform;
    (void)api;

    s_ready = 0;
    s_mod = ts_module();
    if (!s_mod || !s_mod->init || !s_mod->render) return;
    if (s_mod->instance_size > sizeof s_mem) return;

    s_inst = s_mem;
    d.samplerate      = k_samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 0;
    d.output_channels = 1;
    if (s_mod->init(s_inst, &d) != 0) {
        s_inst = 0;
        return;
    }

    /* Push every declared default: an unpushed parameter reads as NaN, and a
     * module whose default is not zero would come up silent. */
    for (i = 0; i < s_mod->num_params; i++)
        s_mod->set_param(s_inst, i, s_mod->params[i].init);

    /* The v1 device gives an oscillator no envelope, so the module's own runs:
     * bypass 0 is the same arrangement as the drumlogue wrapper. */
    s_mod->set_env_bypass(s_inst, 0);

    s_ready = 1;
}

void OSC_CYCLE(const user_osc_param_t * const params, int32_t *yn,
               const uint32_t frames) {
    uint32_t left, i;

    if (yn == NULL) return;
    if (!s_ready) {
        for (i = 0; i < frames; i++) yn[i] = 0;
        return;
    }

    cycle_pitch(params);

    /* The device asks for at least 64 frames; TS_MAX_FRAMES is what the module
     * promised, so a longer block is rendered in pieces. */
    for (left = frames; left != 0u; ) {
        uint32_t n = left > TS_MAX_FRAMES ? TS_MAX_FRAMES : left;

        s_mod->render(s_inst, s_scratch, n);
        for (i = 0; i < n; i++)
            yn[i] = (int32_t)s_scratch[i] * 65536;
        yn += n;
        left -= n;
    }
}

void OSC_NOTEON(const user_osc_param_t * const params) {
    if (!s_ready) return;
    /* v1 hands a user oscillator no velocity: the note is all there is, so
     * every note-on is 127.  A module that scales by velocity will sound at
     * full on all three devices. */
    s_mod->note_on(s_inst, (uint8_t)(params->pitch >> 8), 127);
    cycle_pitch(params);
}

void OSC_NOTEOFF(const user_osc_param_t * const params) {
    if (!s_ready) return;
    s_mod->note_off(s_inst, (uint8_t)(params->pitch >> 8));
}

void OSC_MUTE(const user_osc_param_t * const params) {
    (void)params;
    if (!s_ready) return;
    s_mod->all_notes_off(s_inst);
}

/* Not used by an oscillator: the value hook is the effect side's. */
void OSC_VALUE(uint16_t value) { (void)value; }

void OSC_PARAM(uint16_t index, uint16_t value) {
    if (!s_ready) return;

    /* Six edit parameters are what a v1 oscillator is given (ts_v1.h).  Shape
     * and shift-shape arrive as indices 6 and 7 in the 10-bit range; they are
     * not a knob whose meaning this wrapper can invent, so they are ignored
     * rather than mapped onto whatever the seventh parameter happens to be. */
    if (index >= (uint16_t)TS_V1_PARAM_COUNT) return;
    if (index >= s_mod->num_params) return;
    s_mod->set_param(s_inst, (uint8_t)index, (int32_t)value);
}
