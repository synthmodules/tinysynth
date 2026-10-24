/*
 * modules/tiny/test.c - Tiny-specific checks.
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

int ts_module_test(const ts_module_t *m, void *inst) {
    uint8_t w;
    int j;

    g_mod  = m;
    g_inst = inst;
    failures = 0;

    /* All four waveforms must sound. */
    for (w = 0; w < 4; w++) {
        m->reset(inst);
        m->set_param(inst, TS_P_WAVE, w);
        m->note_on(inst, 72, 127);
        check(render_block() > 100, "waveform audible");
        m->reset(inst);
    }
    m->set_param(inst, TS_P_WAVE, m->params[TS_P_WAVE].init);

    /* A 4 s attack must really take seconds.  A Q15 envelope step would floor
     * to 1 and finish in ~0.68 s at 48 kHz. */
    m->reset(inst);
    m->set_param(inst, TS_P_ATTACK,  127);
    m->set_param(inst, TS_P_SUSTAIN, 127);
    m->set_param(inst, TS_P_LEVEL,   127);
    m->note_on(inst, 60, 127);
    {
        uint32_t early = 0, late;
        for (j = 0; j < 184; j++) {           /* ~0.98 s at 48 kHz */
            uint32_t p = render_block();
            if (p > early) early = p;
        }
        for (j = 0; j < 760; j++) render_block();   /* past 5 s */
        late = render_block();
        check(late > early * 2, "long attack still rising after 1 s");
    }

    /* Leave the module at its declared defaults for any caller. */
    m->reset(inst);
    m->set_param(inst, TS_P_ATTACK,  m->params[TS_P_ATTACK].init);
    m->set_param(inst, TS_P_SUSTAIN, m->params[TS_P_SUSTAIN].init);
    m->set_param(inst, TS_P_LEVEL,   m->params[TS_P_LEVEL].init);
    return failures;
}
