/*
 * modules/drums/test.c - Drums-specific checks.
 *
 * Linked into the generic test/ts_test.c runner when this file exists.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>
#include <stdio.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"

static const ts_module_t *g_mod;
static void              *g_inst;
static ts_q15_t           g_buf[TS_MAX_FRAMES];
static int                failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static uint32_t render_block(void) {
    uint32_t i, peak = 0;
    g_mod->render(g_inst, g_buf, TS_MAX_FRAMES);
    for (i = 0; i < TS_MAX_FRAMES; i++) {
        int32_t a = g_buf[i] < 0 ? -g_buf[i] : g_buf[i];
        if ((uint32_t)a > peak) peak = (uint32_t)a;
    }
    return peak;
}

static int render_until_silent(uint32_t max_blocks) {
    uint32_t i;
    for (i = 0; i < max_blocks; i++)
        if (render_block() == 0) return 1;
    return 0;
}

int ts_module_test(const ts_module_t *m, void *inst) {
    static ts_q15_t kick[TS_MAX_FRAMES];
    uint32_t i, diff = 0;
    uint8_t n;

    g_mod  = m;
    g_inst = inst;
    failures = 0;

    for (n = 0; n < m->num_params; n++)
        m->set_param(inst, n, m->params[n].init);

    /* Both GM notes must sound, and every other note must stay silent. */
    m->reset(inst);
    m->note_on(inst, 36, 127);
    check(render_block() > 100, "kick audible");

    m->reset(inst);
    m->note_on(inst, 38, 127);
    check(render_block() > 100, "snare audible");

    m->reset(inst);
    m->note_on(inst, 60, 127);
    check(render_block() == 0, "unmapped note is silent");

    /* The two instruments must not be the same sound. */
    m->reset(inst);
    m->note_on(inst, 36, 127);
    m->render(inst, kick, TS_MAX_FRAMES);
    m->reset(inst);
    m->note_on(inst, 38, 127);
    m->render(inst, g_buf, TS_MAX_FRAMES);
    for (i = 0; i < TS_MAX_FRAMES; i++) {
        int32_t d = (int32_t)kick[i] - (int32_t)g_buf[i];
        diff += (uint32_t)(d < 0 ? -d : d);
    }
    check(diff > 0, "kick and snare differ");

    /* A one-shot decays without a note-off. */
    m->reset(inst);
    m->note_on(inst, 36, 127);
    check(render_until_silent(2048), "one-shot decays to silence");

    m->reset(inst);
    return failures;
}
