/*
 * test/nts1mk2_test.c - the NTS-1 mkII wrapper (wrap/nts1mk2/unit.c), built
 * natively.
 *
 * Build: make nts1mk2test [NTS1MK2TEST_MODULE=<name>]
 *
 * It runs against the reference module modules/tiny whatever MODULE is being
 * worked on, the way test/v1_test.c does, and drives the entry points the
 * instrument's loader resolves out of the unit:
 *
 *   unit_init, unit_render, unit_set_param_value, unit_get_param_value,
 *   unit_get_param_str_value, unit_note_on/off, unit_all_note_off, ...
 *
 * Everything the wrapper does is checked against a module instance driven
 * directly -- the same module, the same defaults, the same notes and the same
 * pitch -- so the reference is the module's own behaviour rather than a number
 * written down here.  The wrapper's output is the module's Q15 sample over
 * 32768, computed with the same expression in both places, so the comparison
 * is exact.
 *
 * The fake runtime context is the ABI's own struct from
 * wrap/logue/nts1mk2_unit.h.  On a 64-bit host that struct is wider than the
 * arm32 one (the trailing function pointer is 8 bytes), but the wrapper only
 * reads `pitch` from it, so the test is about the wrapper's behaviour and not
 * about the layout -- the layout is asserted at compile time on arm32.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdio.h>
#include <string.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "nts1mk2_unit.h"

/* The unit's entry points (wrap/nts1mk2/unit.c). */
extern const unit_header_t unit_header;
int8_t      unit_init(const unit_runtime_desc_t *desc);
void        unit_teardown(void);
void        unit_reset(void);
void        unit_render(const float *in, float *out, uint32_t frames);
void        unit_set_param_value(uint8_t id, int32_t value);
int32_t     unit_get_param_value(uint8_t id);
const char *unit_get_param_str_value(uint8_t id, int32_t value);
void        unit_note_on(uint8_t note, uint8_t velocity);
void        unit_note_off(uint8_t note);
void        unit_all_note_off(void);
void        unit_pitch_bend(uint16_t bend);
void        unit_channel_pressure(uint8_t pressure);
void        unit_aftertouch(uint8_t note, uint8_t pressure);
void        unit_set_tempo(uint32_t tempo);
void        unit_tempo_4ppqn_tick(uint32_t counter);

#define SAMPLERATE 48000u
#define LONG_FRAMES (TS_MAX_FRAMES + 44u)
#define BLOCKS 4

static unit_runtime_osc_context_t g_ctx;

static const ts_module_t *g_ref;
static uint8_t            g_ref_mem[TS_MAX_INSTANCE_BYTES];
static ts_q15_t           g_q15[TS_MAX_FRAMES];

static float g_w[BLOCKS][TS_MAX_FRAMES];
static float g_r[BLOCKS][TS_MAX_FRAMES];
static float g_w2[BLOCKS][TS_MAX_FRAMES];
static float g_r2[BLOCKS][TS_MAX_FRAMES];
static float g_long1[LONG_FRAMES];
static float g_long2[LONG_FRAMES];

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static int same(const float *a, const float *b, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int any_audible(const float *a, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] != 0.0f) return 1;
    return 0;
}

/* --------------------------------------------------------------- runtime --- */

static unit_runtime_desc_t make_desc(void) {
    unit_runtime_desc_t d;

    memset(&d, 0, sizeof d);
    d.target          = NTS1MK2_TARGET_OSC;
    d.api             = NTS1MK2_API_VERSION;
    d.samplerate      = SAMPLERATE;
    d.frames_per_buffer = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 2;
    d.output_channels = 1;
    d.hooks.runtime_context = &g_ctx;
    return d;
}

/* A fresh wrapper, as a patch load leaves it: every default pushed, the
 * module's envelope enabled, nothing playing. */
static void wrapper_start(void) {
    unit_runtime_desc_t d = make_desc();

    memset(&g_ctx, 0, sizeof g_ctx);
    g_ctx.pitch = (uint16_t)(60u << 8);
    check(unit_init(&d) == NTS1MK2_ERR_NONE, "wrapper init");
}

/* ------------------------------------------------------------- reference --- */

static void ref_start(void) {
    ts_desc_t d;
    uint8_t i;

    g_ref = ts_module();
    d.samplerate      = SAMPLERATE;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 0;
    d.output_channels = 1;
    check(g_ref->init(g_ref_mem, &d) == 0, "reference init");

    for (i = 0; i < g_ref->num_params; i++)
        g_ref->set_param(g_ref_mem, i, g_ref->params[i].init);
    g_ref->set_env_bypass(g_ref_mem, 0);
}

static void ref_pitch(uint16_t pitch) {
    uint32_t q16 = ((uint32_t)(pitch >> 8) << 16) |
                   ((uint32_t)(pitch & 0xFFu) << 8);
    uint8_t  v, voices = g_ref->max_voices;

    if (voices > TS_MAX_VOICES) voices = (uint8_t)TS_MAX_VOICES;
    for (v = 0; v < voices; v++) g_ref->voice_pitch(g_ref_mem, v, q16);
}

/* Render into floats, chunked and converted exactly the way the wrapper
 * chunks and converts, so a block longer than TS_MAX_FRAMES is still the same
 * stream. */
static void ref_render(float *out, uint32_t frames) {
    uint32_t left;

    for (left = frames; left != 0u; ) {
        uint32_t n = left > TS_MAX_FRAMES ? TS_MAX_FRAMES : left;
        uint32_t i;

        g_ref->render(g_ref_mem, g_q15, n);
        for (i = 0; i < n; i++)
            *out++ = (float)g_q15[i] * (1.0f / 32768.0f);
        left -= n;
    }
}

/* Four blocks of a note, from the wrapper. */
static void wrapper_stream(int index, int value, float out[BLOCKS][TS_MAX_FRAMES]) {
    int b;

    wrapper_start();
    if (index >= 0) unit_set_param_value((uint8_t)index, value);
    unit_note_on(60, 127);
    for (b = 0; b < BLOCKS; b++)
        unit_render(0, out[b], TS_MAX_FRAMES);
}

/* The same four blocks, from a module driven directly. */
static void ref_stream(int index, int value, float out[BLOCKS][TS_MAX_FRAMES]) {
    int b;

    ref_start();
    if (index >= 0)
        g_ref->set_param(g_ref_mem, (uint8_t)index, value);
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    for (b = 0; b < BLOCKS; b++) ref_render(out[b], TS_MAX_FRAMES);
}

int main(void) {
    unit_runtime_desc_t d;
    float buf[TS_MAX_FRAMES];
    int b, i;

    /* ---- what a device may do before the unit is initialised ------------- */

    for (b = 0; b < (int)TS_MAX_FRAMES; b++) buf[b] = 1.0f;
    unit_render(0, buf, TS_MAX_FRAMES);
    check(!any_audible(buf, TS_MAX_FRAMES), "a render before init is silence");

    check(unit_get_param_value(0) == unit_header.params[0].init,
          "a value read before init is the declared default");
    check(unit_get_param_str_value(0, 0) != 0,
          "a string read before init still answers");

    /* ---- the descriptor the unit refuses -------------------------------- */

    memset(&g_ctx, 0, sizeof g_ctx);
    d = make_desc();
    d.target = 0x0404u;
    check(unit_init(&d) == NTS1MK2_ERR_TARGET, "a foreign target is refused");
    d = make_desc();
    d.api = 0x00030000u;
    check(unit_init(&d) == NTS1MK2_ERR_API, "a foreign api major is refused");
    d = make_desc();
    d.samplerate = 44100u;
    check(unit_init(&d) == NTS1MK2_ERR_SAMPLERATE, "44.1 kHz is refused");
    d = make_desc();
    d.input_channels = 0;
    check(unit_init(&d) == NTS1MK2_ERR_GEOMETRY, "mono input is refused");
    d = make_desc();
    d.output_channels = 2;
    check(unit_init(&d) == NTS1MK2_ERR_GEOMETRY, "stereo output is refused");

    for (b = 0; b < (int)TS_MAX_FRAMES; b++) buf[b] = 1.0f;
    unit_render(0, buf, TS_MAX_FRAMES);
    check(!any_audible(buf, TS_MAX_FRAMES),
          "a refused descriptor leaves the unit silent");

    /* ---- the header the instrument reads --------------------------------- */

    check(unit_header.header_size == sizeof(unit_header_t),
          "the header reports its size");
    check(unit_header.target == NTS1MK2_TARGET_OSC,
          "the header names the oscillator target");
    check(unit_header.api == NTS1MK2_API_VERSION, "the header carries api 2.0.0");
    check(strcmp(unit_header.name, TS_MODULE_NAME) == 0,
          "the header carries the module's name");
    check(unit_header.num_params == (uint32_t)TS_PARAM_COUNT,
          "the header declares every module parameter");
    for (i = 0; i < (int)TS_PARAM_COUNT; i++) {
        const ts_module_t *m = ts_module();
        check(unit_header.params[i].min == m->params[i].min,
              "a header row carries the module's minimum");
        check(unit_header.params[i].max == m->params[i].max,
              "a header row carries the module's maximum");
        check(unit_header.params[i].init == m->params[i].init,
              "a header row carries the module's default");
        check(unit_header.params[i].name[0] != '\0',
              "a header row names the parameter");
        check(unit_header.params[i].type == NTS1MK2_PTYPE_STRINGS,
              "a header row asks for strings");
    }

    /* ---- the audio is the module's own, sample for sample --------------- */

    wrapper_stream(-1, 0, g_w);
    ref_stream(-1, 0, g_r);
    check(same(&g_w[0][0], &g_r[0][0], BLOCKS * TS_MAX_FRAMES),
          "the first blocks are the module's own defaults, sample for sample");
    check(any_audible(&g_w[0][0], BLOCKS * TS_MAX_FRAMES),
          "the wrapper is audible");

    /* ---- defaults are readable, and equal the declared ones -------------- */

    for (i = 0; i < (int)TS_PARAM_COUNT; i++)
        check(unit_get_param_value((uint8_t)i) == unit_header.params[i].init,
              "a default reads back as declared");

    /* ---- an edit parameter reaches the module --------------------------- */

    wrapper_stream(0, 2, g_w2);
    ref_stream(0, 2, g_r2);
    check(same(&g_w2[0][0], &g_r2[0][0], BLOCKS * TS_MAX_FRAMES),
          "an edit parameter is passed to the module unchanged");
    check(!same(&g_w[0][0], &g_w2[0][0], BLOCKS * TS_MAX_FRAMES),
          "changing the first parameter changes the audio");
    check(unit_get_param_value(0) == 2, "the set value reads back unchanged");

    /* ---- out-of-range values are clamped to the header's row ------------ */

    wrapper_start();
    unit_set_param_value(0, 9999);
    check(unit_get_param_value(0) == unit_header.params[0].max,
          "a value above the maximum is clamped");
    wrapper_start();
    unit_set_param_value(0, -7);
    check(unit_get_param_value(0) == unit_header.params[0].min,
          "a value below the minimum is clamped");

    wrapper_stream(0, 9999, g_w2);
    ref_stream(0, unit_header.params[0].max, g_r2);
    check(same(&g_w2[0][0], &g_r2[0][0], BLOCKS * TS_MAX_FRAMES),
          "a clamped value is what the module is given");

    /* ---- the readout string --------------------------------------------- */

    if (TS_PARAM_COUNT > 0) {
        check(strcmp(unit_get_param_str_value(0, 3), "Sine") == 0,
              "an enum value is spelled by the module");
        check(strcmp(unit_get_param_str_value(0, 9999), "Sine") == 0,
              "an out-of-range enum is read out clamped");
        check(strcmp(unit_get_param_str_value(1, 96), "96") == 0,
              "a plain value is decimal");
        check(strcmp(unit_get_param_str_value(1, 9999), "127") == 0,
              "a clamped plain value shows the maximum");
        check(unit_get_param_str_value((uint8_t)TS_P_COUNT, 0) == 0,
              "an id past the last parameter has no string");
    }

    /* ---- pitch arrives every block, fraction included ------------------- */

    wrapper_start();
    unit_note_on(60, 127);
    unit_render(0, g_w[0], TS_MAX_FRAMES);
    g_ctx.pitch = (uint16_t)((60u << 8) | 128u);
    unit_render(0, g_w[1], TS_MAX_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_r[0], TS_MAX_FRAMES);
    ref_pitch((uint16_t)((60u << 8) | 128u));
    ref_render(g_r[1], TS_MAX_FRAMES);
    check(same(g_w[1], g_r[1], TS_MAX_FRAMES),
          "the block's pitch, fraction included, reaches the module");

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_r[0], TS_MAX_FRAMES);
    ref_render(g_r[1], TS_MAX_FRAMES);
    check(!same(g_w[1], g_r[1], TS_MAX_FRAMES),
          "publishing the pitch only at note-on would sound different");

    /* ---- the instrument's bend is already in the context pitch ---------- */

    wrapper_start();
    unit_note_on(60, 127);
    unit_pitch_bend(12000);
    for (b = 0; b < BLOCKS; b++) unit_render(0, g_w[b], TS_MAX_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    for (b = 0; b < BLOCKS; b++) ref_render(g_r[b], TS_MAX_FRAMES);
    check(same(&g_w[0][0], &g_r[0][0], BLOCKS * TS_MAX_FRAMES),
          "unit_pitch_bend is a no-op: the context pitch is authoritative");

    /* ---- a block longer than the module's maximum is rendered in pieces - */

    wrapper_start();
    unit_note_on(60, 127);
    unit_render(0, g_long1, LONG_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_long2, LONG_FRAMES);
    check(same(g_long1, g_long2, LONG_FRAMES),
          "a block longer than TS_MAX_FRAMES is the same stream, in pieces");

    /* ---- a velocity past 127 is clamped, a note past 127 too ------------ */

    wrapper_start();
    unit_note_on(60, 200);
    unit_render(0, g_w[0], TS_MAX_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_r[0], TS_MAX_FRAMES);
    check(same(g_w[0], g_r[0], TS_MAX_FRAMES),
          "a velocity above 127 is clamped");

    /* ---- a gate without a note number drives the gate hooks ------------- */

    wrapper_start();
    unit_note_on(0xFFu, 100);
    unit_render(0, g_w[0], TS_MAX_FRAMES);
    unit_note_off(0xFFu);
    for (b = 1; b < BLOCKS; b++) unit_render(0, g_w[b], TS_MAX_FRAMES);

    ref_start();
    g_ref->gate_on(g_ref_mem, 100);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_r[0], TS_MAX_FRAMES);
    g_ref->gate_off(g_ref_mem);
    for (b = 1; b < BLOCKS; b++) ref_render(g_r[b], TS_MAX_FRAMES);
    check(same(&g_w[0][0], &g_r[0][0], BLOCKS * TS_MAX_FRAMES),
          "note 0xFF is a gate, not a note");

    /* ---- all-notes-off, and the control calls a v1 unit does not have --- */

    wrapper_start();
    unit_note_on(60, 127);
    unit_render(0, g_w[0], TS_MAX_FRAMES);
    unit_channel_pressure(64);
    unit_aftertouch(60, 64);
    unit_set_tempo((uint32_t)(120u << 16));
    unit_tempo_4ppqn_tick(0);
    unit_all_note_off();
    for (b = 1; b < BLOCKS; b++) unit_render(0, g_w[b], TS_MAX_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch((uint16_t)(60u << 8));
    ref_render(g_r[0], TS_MAX_FRAMES);
    g_ref->all_notes_off(g_ref_mem);
    for (b = 1; b < BLOCKS; b++) ref_render(g_r[b], TS_MAX_FRAMES);
    check(same(&g_w[0][0], &g_r[0][0], BLOCKS * TS_MAX_FRAMES),
          "all-notes-off silences the module; pressure and tempo are harmless");

    /* ---- after teardown the unit is silent again ------------------------ */

    unit_teardown();
    for (b = 0; b < (int)TS_MAX_FRAMES; b++) buf[b] = 1.0f;
    unit_render(0, buf, TS_MAX_FRAMES);
    check(!any_audible(buf, TS_MAX_FRAMES), "a render after teardown is silence");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: NTS-1 mkII wrapper, %s, %d parameters\n",
           TS_MODULE_NAME, (int)TS_PARAM_COUNT);
    return 0;
}
