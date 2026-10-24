/*
 * test/v1_test.c - the logue SDK v1 wrapper (wrap/v1/unit.c), built natively.
 *
 * Build: make v1test [V1TEST_MODULE=<name>]
 *
 * It runs against the reference module modules/tiny whatever MODULE is being
 * worked on: the sixth parameter there is SUSTAIN and the seventh RELEASE,
 * which is what makes the six-parameter cap observable.
 *
 * The real headers are the SDK's and do not compile off an ARM target, so
 * test/v1/userosc.h stands in for <userosc.h> and this drives the entry points
 * the device's loader resolves out of the 64-byte hook table:
 * _hook_init, _hook_param, _hook_on, _hook_off, _hook_mute, _hook_value and
 * _hook_cycle.
 *
 * Everything the wrapper does is checked against a module instance driven
 * directly -- the same module, the same defaults, the same notes -- so the
 * reference is the module's own behaviour rather than a number written down
 * here.  The Q31 conversion makes that an exact comparison: a wrapper sample
 * is the module's Q15 sample times 65536, and any drift in the wrapper shows
 * as a differing sample.
 *
 * The three v1 devices differ only in the platform id their inc/userprg.h
 * gives the hook table and in the package extension; each package is built
 * from this same source against a different platform's headers
 * (logue/build-v1.sh), so nothing here is per-device and nothing here can tell
 * the three payloads apart.  That is the point of the check: one source.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_v1.h"
#include "userosc.h"

#define BLOCKS 4
#define LONG_FRAMES (TS_MAX_FRAMES + 44u)

static const ts_module_t *g_ref;
static uint8_t            g_ref_mem[TS_MAX_INSTANCE_BYTES];
static ts_q15_t           g_q15[TS_MAX_FRAMES];

static int32_t g_w1[BLOCKS][TS_MAX_FRAMES];
static int32_t g_w2[BLOCKS][TS_MAX_FRAMES];
static int32_t g_r1[BLOCKS][TS_MAX_FRAMES];
static int32_t g_r2[BLOCKS][TS_MAX_FRAMES];
static int32_t g_long1[LONG_FRAMES];
static int32_t g_long2[LONG_FRAMES];

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static int same(const int32_t *a, const int32_t *b, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int any_audible(const int32_t *a, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] != 0) return 1;
    return 0;
}

/* The wrapper's output is Q31: a sample beyond the Q15 range is the one
 * observable difference between "converted" and "passed through". */
static int any_beyond_q15(const int32_t *a, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] > 32767 || a[i] < -32768) return 1;
    return 0;
}

/* ------------------------------------------------------------- reference --- */

static void ref_start(void) {
    ts_desc_t d;
    uint8_t i;

    g_ref = ts_module();
    d.samplerate      = k_samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 0;
    d.output_channels = 1;
    check(g_ref->init(g_ref_mem, &d) == 0, "reference init");

    /* The wrapper pushes every declared default; the reference must too, or
     * the comparison would be against NaN and prove nothing. */
    for (i = 0; i < g_ref->num_params; i++)
        g_ref->set_param(g_ref_mem, i, g_ref->params[i].init);
    g_ref->set_env_bypass(g_ref_mem, 0);
}

static void ref_pitch(uint32_t note_q16) {
    uint8_t v;

    for (v = 0; v < g_ref->max_voices && v < TS_MAX_VOICES; v++)
        g_ref->voice_pitch(g_ref_mem, v, note_q16);
}

/* Render into Q31, chunked exactly the way the wrapper chunks, so a
 * longer-than-TS_MAX_FRAMES block is compared with the same stream a device
 * would have heard. */
static void ref_render(int32_t *out, uint32_t frames) {
    uint32_t left;

    for (left = frames; left != 0u; ) {
        uint32_t n = left > TS_MAX_FRAMES ? TS_MAX_FRAMES : left;
        uint32_t i;

        g_ref->render(g_ref_mem, g_q15, n);
        for (i = 0; i < n; i++)
            out[i] = (int32_t)g_q15[i] * 65536;
        out  += n;
        left -= n;
    }
}

/* ------------------------------------------------------------- scenarios --- */

/* Four blocks from the wrapper.  `index` -1 means no edit parameter; anything
 * else is pushed after init and before the note, which is the order a device
 * uses when a patch loads. */
static void wrapper_stream(int index, int value,
                           int32_t out[BLOCKS][TS_MAX_FRAMES]) {
    user_osc_param_t p = {0};
    int b;

    _hook_init(0, 0);
    if (index >= 0) _hook_param((uint16_t)index, (uint16_t)value);
    p.pitch = (uint16_t)(60u << 8);
    _hook_on(&p);
    for (b = 0; b < BLOCKS; b++) _hook_cycle(&p, out[b], TS_MAX_FRAMES);
}

static void ref_stream(int index, int value,
                       int32_t out[BLOCKS][TS_MAX_FRAMES]) {
    int b;

    ref_start();
    if (index >= 0)
        g_ref->set_param(g_ref_mem, (uint8_t)index, value);
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    for (b = 0; b < BLOCKS; b++) ref_render(out[b], TS_MAX_FRAMES);
}

/* The same four blocks, but with a note-off after the first: the only way a
 * release parameter can show at all. */
static void wrapper_release_stream(int index, int value,
                                   int32_t out[BLOCKS][TS_MAX_FRAMES]) {
    user_osc_param_t p = {0};
    int b;

    _hook_init(0, 0);
    p.pitch = (uint16_t)(60u << 8);
    _hook_on(&p);
    _hook_cycle(&p, out[0], TS_MAX_FRAMES);
    if (index >= 0) _hook_param((uint16_t)index, (uint16_t)value);
    _hook_off(&p);
    for (b = 1; b < BLOCKS; b++) _hook_cycle(&p, out[b], TS_MAX_FRAMES);
}

static void ref_release_stream(int index, int value,
                               int32_t out[BLOCKS][TS_MAX_FRAMES]) {
    int b;

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    ref_render(out[0], TS_MAX_FRAMES);
    if (index >= 0)
        g_ref->set_param(g_ref_mem, (uint8_t)index, value);
    g_ref->note_off(g_ref_mem, 60);
    for (b = 1; b < BLOCKS; b++) ref_render(out[b], TS_MAX_FRAMES);
}

/* The tail of a long held note, after the default decay has run its course.
 * This is how a late parameter becomes observable: for the first few blocks
 * the envelope is still above both sustain levels and the two runs are
 * identical, so only a note held past the decay tells them apart.  On the
 * reference module the sixth parameter is SUSTAIN, whose decay is
 * 1 + 40*40*4000/127^2 ms, so 96 blocks (512 ms) is past it. */
static void wrapper_sustain_tail(int value, int32_t *out) {
    user_osc_param_t p = {0};
    int32_t tmp[TS_MAX_FRAMES];
    int b;

    _hook_init(0, 0);
    if (value >= 0) _hook_param(5, (uint16_t)value);
    p.pitch = (uint16_t)(60u << 8);
    _hook_on(&p);
    for (b = 0; b < 96; b++) _hook_cycle(&p, b == 95 ? out : tmp, TS_MAX_FRAMES);
}

static void ref_sustain_tail(int value, int32_t *out) {
    int32_t tmp[TS_MAX_FRAMES];
    int b;

    ref_start();
    if (value >= 0) g_ref->set_param(g_ref_mem, 5, value);
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    for (b = 0; b < 96; b++)
        ref_render(b == 95 ? out : tmp, TS_MAX_FRAMES);
}

/* Two blocks, the second at a different pitch.  v1 hands the pitch over on
 * every block, so the second block's increment has to come from the second
 * pitch, not the note-on one. */
static void wrapper_pitch_block(uint16_t second_pitch, int32_t *out) {
    user_osc_param_t p = {0};
    int32_t first[TS_MAX_FRAMES];

    _hook_init(0, 0);
    p.pitch = (uint16_t)(60u << 8);
    _hook_on(&p);
    _hook_cycle(&p, first, TS_MAX_FRAMES);
    p.pitch = second_pitch;
    _hook_cycle(&p, out, TS_MAX_FRAMES);
}

static void ref_pitch_block(uint32_t second_q16, int32_t *out) {
    int32_t first[TS_MAX_FRAMES];

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    ref_render(first, TS_MAX_FRAMES);
    ref_pitch(second_q16);
    ref_render(out, TS_MAX_FRAMES);
}

int main(void) {
    user_osc_param_t p = {0};
    int32_t buf[TS_MAX_FRAMES];
    int b;

    /* Before _hook_init, and before the template's _entry has zeroed .bss, a
     * device may still call the hooks.  A wrapper that rendered from an
     * uninitialised module would play whatever the memory held. */
    for (b = 0; b < (int)TS_MAX_FRAMES; b++) buf[b] = 0x7f;
    _hook_cycle(&p, buf, TS_MAX_FRAMES);
    check(!any_audible(buf, TS_MAX_FRAMES),
          "a cycle before init is silence");

    /* The value hook is the effect side's and must be harmless here. */
    _hook_value(123);

    check(TS_V1_PARAM_COUNT == 6, "a v1 oscillator is given six parameters");
    check(TS_PARAM_COUNT > TS_V1_PARAM_COUNT,
          "the module under test declares more than six, so the cap is exercised");

    /* ---- every default reaches the module, and the audio is the module's */
    wrapper_stream(-1, 0, g_w1);
    ref_stream(-1, 0, g_r1);
    check(same(&g_w1[0][0], &g_r1[0][0], BLOCKS * TS_MAX_FRAMES),
          "the first blocks are the module's own defaults, sample for sample");
    check(any_audible(&g_w1[0][0], BLOCKS * TS_MAX_FRAMES),
          "the wrapper is audible");
    check(any_beyond_q15(&g_w1[0][0], BLOCKS * TS_MAX_FRAMES),
          "the output is Q31 (a Q15 sample times 65536)");

    /* ---- an edit parameter reaches the module */
    wrapper_stream(0, 1, g_w2);
    ref_stream(0, 1, g_r2);
    check(same(&g_w2[0][0], &g_r2[0][0], BLOCKS * TS_MAX_FRAMES),
          "an edit parameter is passed to the module unchanged");
    check(!same(&g_w1[0][0], &g_w2[0][0], BLOCKS * TS_MAX_FRAMES),
          "changing the first parameter changes the audio");

    /* ---- the sixth parameter is the last one that is passed */
    wrapper_sustain_tail(127, g_w1[0]);
    ref_sustain_tail(127, g_r1[0]);
    ref_sustain_tail(-1, g_r2[0]);
    check(same(g_w1[0], g_r1[0], TS_MAX_FRAMES),
          "the sixth edit parameter reaches the module");
    check(!same(g_r2[0], g_r1[0], TS_MAX_FRAMES),
          "the sixth parameter is audible, so that check can fail");

    /* ---- the seventh is refused, not folded onto the shape */
    wrapper_release_stream(6, 127, g_w2);
    ref_release_stream(-1, 0, g_r1);
    ref_release_stream(6, 127, g_r2);
    check(same(&g_w2[0][0], &g_r1[0][0], BLOCKS * TS_MAX_FRAMES),
          "a parameter past the sixth is refused");
    check(!same(&g_r1[0][0], &g_r2[0][0], BLOCKS * TS_MAX_FRAMES),
          "the refused parameter would have been audible, so that check can fail");

    /* ---- the pitch fraction arrives on every block */
    wrapper_pitch_block((uint16_t)((60u << 8) | 128u), g_w1[0]);
    ref_pitch_block((60u << 16) | (128u << 8), g_r1[0]);
    ref_pitch_block(60u << 16, g_r2[0]);
    check(same(g_w1[0], g_r1[0], TS_MAX_FRAMES),
          "the block's pitch, fraction included, reaches the module");
    check(!same(g_w1[0], g_r2[0], TS_MAX_FRAMES),
          "publishing the pitch only at note-on would sound different");

    /* ---- a block longer than the module's maximum is rendered in pieces */
    _hook_init(0, 0);
    p.pitch = (uint16_t)(60u << 8);
    _hook_on(&p);
    _hook_cycle(&p, g_long1, LONG_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    ref_render(g_long2, LONG_FRAMES);
    check(same(g_long1, g_long2, LONG_FRAMES),
          "a block longer than TS_MAX_FRAMES is the same stream, in pieces");

    /* ---- mute is the hook v1 has and v2 does not */
    _hook_init(0, 0);
    _hook_on(&p);
    _hook_cycle(&p, g_w1[0], TS_MAX_FRAMES);
    _hook_mute(&p);
    for (b = 1; b < BLOCKS; b++) _hook_cycle(&p, g_w1[b], TS_MAX_FRAMES);

    ref_start();
    g_ref->note_on(g_ref_mem, 60, 127);
    ref_pitch(60u << 16);
    ref_render(g_r1[0], TS_MAX_FRAMES);
    g_ref->all_notes_off(g_ref_mem);
    for (b = 1; b < BLOCKS; b++) ref_render(g_r1[b], TS_MAX_FRAMES);
    check(same(&g_w1[0][0], &g_r1[0][0], BLOCKS * TS_MAX_FRAMES),
          "mute silences every voice, the way all-notes-off does");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: v1 wrapper, %s, %d of %d parameters reachable\n",
           TS_MODULE_NAME, (int)TS_V1_PARAM_COUNT, (int)TS_PARAM_COUNT);
    return 0;
}
