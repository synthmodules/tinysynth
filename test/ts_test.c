/*
 * ts_test.c - native checks for the tinysynth core.
 *
 * Build: make check
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>
#include <stdio.h>

#include "tinysynth.h"

static const ts_module_t *g_mod;
static void              *g_inst;
static int                failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static uint32_t render(int16_t *out, uint32_t frames) {
    uint32_t i, peak = 0;
    g_mod->render(g_inst, out, frames);
    for (i = 0; i < frames; i++) {
        int32_t a = out[i] < 0 ? -out[i] : out[i];
        if ((uint32_t)a > peak) peak = (uint32_t)a;
    }
    return peak;
}

int main(void) {
    const ts_module_t *m = ts_module();
    static uint8_t mem[TS_MAX_INSTANCE_BYTES];
    static int16_t buf[2048];
    ts_desc_t desc;
    ts_desc_t bad;
    uint8_t i;
    int j;

    check(m != 0, "module entry");
    if (!m) return 1;
    g_mod  = m;
    g_inst = mem;

    check(m->abi_version == TS_ABI_VERSION, "abi version");
    check(m->struct_size >= sizeof(ts_module_t), "vtable size");
    check(m->num_params == TS_MAX_PARAMS, "num params");
    check(m->num_params <= TS_MAX_PARAMS, "param limit");
    check(m->max_voices == TS_MAX_VOICES, "voice count");
    check(m->instance_size <= TS_MAX_INSTANCE_BYTES, "instance fits");
    check(m->params != 0, "param table");

    for (i = 0; i < m->num_params; i++) {
        check(m->params[i].name && m->params[i].name[0], "param name");
        check(m->params[i].min <= m->params[i].init, "param min <= init");
        check(m->params[i].init <= m->params[i].max, "param init <= max");
        check(m->params[i].min <= m->params[i].max, "param min <= max");
    }

    desc.samplerate = 48000;
    desc.max_frames = TS_MAX_FRAMES;
    desc.input_channels = 0;
    desc.output_channels = 2;
    check(m->init(mem, &desc) == 0, "init 48 kHz");

    bad.samplerate = 4000;
    bad.max_frames = 64;
    bad.input_channels = 0;
    bad.output_channels = 2;
    check(m->init(mem, &bad) != 0, "reject 4 kHz");

    check(m->init(mem, &desc) == 0, "re-init 48 kHz");
    for (i = 0; i < m->num_params; i++) {
        m->set_param(mem, i, m->params[i].init);
        check(m->get_param(mem, i) == m->params[i].init, "default read-back");
    }

    check(render(buf, 256) == 0, "silence before note");

    m->reset(mem);
    m->note_on(mem, 60, 100);
    check(render(buf, 1024) > 1000, "note on is audible");

    m->note_off(mem, 60);
    for (j = 0; j < 20; j++) render(buf, 2048);
    check(render(buf, 256) == 0, "release reaches silence");

    /* Every parameter at both ends must stay bounded. */
    for (i = 0; i < m->num_params; i++) {
        m->set_param(mem, i, m->params[i].min);
        m->note_on(mem, 48, 127);
        render(buf, 512);
        m->set_param(mem, i, m->params[i].max);
        render(buf, 512);
        m->all_notes_off(mem);
        for (j = 0; j < 4; j++) render(buf, 2048);
        m->set_param(mem, i, m->params[i].init);
    }

    /* A 4 s attack must really take seconds.  A Q15 envelope step would floor
     * to 1 and finish in ~0.68 s at 48 kHz. */
    m->reset(mem);
    m->set_param(mem, 3, 127);   /* ATTACK  */
    m->set_param(mem, 5, 127);   /* SUSTAIN */
    m->set_param(mem, 8, 127);   /* LEVEL   */
    m->note_on(mem, 60, 127);
    {
        uint32_t early = 0, late;
        for (j = 0; j < 46; j++) {                 /* ~0.98 s */
            uint32_t p = render(buf, 1024);
            if (p > early) early = p;
        }
        for (j = 0; j < 190; j++) render(buf, 1024);  /* past 5 s */
        late = render(buf, 1024);
        check(late > early * 2, "long attack still rising after 1 s");
    }
    m->set_param(mem, 3, m->params[3].init);
    m->set_param(mem, 5, m->params[5].init);
    m->set_param(mem, 8, m->params[8].init);

    /* All four waveforms. */
    for (i = 0; i < 4; i++) {
        m->reset(mem);
        m->set_param(mem, 0, i);
        m->note_on(mem, 72, 127);
        check(render(buf, 512) > 100, "waveform audible");
        m->note_off(mem, 72);
    }

    /* Per-voice API used by oscillator-slot wrappers. */
    m->reset(mem);
    m->set_env_bypass(mem, 1);
    m->voice_on(mem, 3, 60, 127);
    m->voice_pitch(mem, 3, 60u << 16);
    check(render(buf, 512) > 100, "voice render audible");
    m->voice_off(mem, 3);
    check(render(buf, 256) == 0, "bypass voice off is silent");
    m->set_env_bypass(mem, 0);

    /* Bend must not break rendering. */
    m->reset(mem);
    m->note_on(mem, 60, 100);
    m->pitch_bend(mem, 0);
    check(render(buf, 512) > 100, "bend down audible");
    m->pitch_bend(mem, 16383);
    check(render(buf, 512) > 100, "bend up audible");
    m->all_notes_off(mem);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: %s, %u params, %u voices, %u-byte instance\n",
           m->name, (unsigned)m->num_params, (unsigned)m->max_voices,
           (unsigned)m->instance_size);
    return 0;
}
