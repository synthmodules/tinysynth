/*
 * test/ts_test.c - generic checks every tinysynth module must pass.
 *
 * Build: make check [MODULE=<name>]
 *
 * A module may add modules/<name>/test.c defining
 *     int ts_module_test(const ts_module_t *m, void *inst);
 * The Makefile compiles it in and adds its failure count.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"

#ifdef TS_HAVE_MODULE_TEST
int ts_module_test(const ts_module_t *m, void *inst);
#endif

static const ts_module_t *g_mod;
static void              *g_inst;
static ts_q15_t           g_buf[TS_MAX_FRAMES];
static ts_q15_t           g_fx_in[TS_MAX_FRAMES * TS_MAX_CHANNELS];
static ts_q15_t           g_fx_out[TS_MAX_FRAMES * TS_MAX_CHANNELS];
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

static void push_defaults(void) {
    uint8_t i;
    for (i = 0; i < g_mod->num_params; i++)
        g_mod->set_param(g_inst, i, g_mod->params[i].init);
}

int main(void) {
    const ts_module_t *m = ts_module();
    static uint8_t mem[TS_MAX_INSTANCE_BYTES];
    ts_desc_t desc;
    ts_desc_t bad;
    uint8_t i, voice;
    int j;
    int is_fx;

    check(m != 0, "module entry");
    if (!m) return 1;
    g_mod  = m;
    g_inst = mem;
    /* Role test: effect module = audio input + render_fx(). All others are
     * synth modules. The size guard makes an older module a synth. */
    is_fx = TS_MODULE_IS_EFFECT(m);

    check(m->abi_version == TS_ABI_VERSION, "abi version");
    check(TS_ABI_OK(m->abi_version), "abi compatible");
    check(m->struct_size >= sizeof(ts_module_t), "vtable size");
    check(m->name && m->name[0], "module name");
    check(m->params != 0, "param table");
    check(m->num_params <= TS_MAX_PARAMS, "param limit");
    check(m->max_voices <= TS_MAX_VOICES, "voice count");
    check(m->instance_size <= TS_MAX_INSTANCE_BYTES, "instance fits");
    check(m->max_frames == TS_MAX_FRAMES, "frame limit");

    check(m->init && m->reset, "init/reset callbacks");
    check(m->set_param && m->get_param, "param callbacks");

    for (i = 0; i < m->num_params; i++) {
        check(m->params[i].name && m->params[i].name[0], "param name");
        check(m->params[i].min < m->params[i].max, "param min < max");
        check(m->params[i].min <= m->params[i].init, "param min <= init");
        check(m->params[i].init <= m->params[i].max, "param init <= max");
    }

    if (is_fx) {
        /* An effect: an audio input and render_fx() instead of render(). */
        uint8_t in_ch = m->in_channels, out_ch = m->out_channels;
        uint32_t f, k, peak = 0;

        check(m->render_fx != 0, "render_fx");
        check(in_ch <= TS_MAX_CHANNELS, "input channel count");
        check(out_ch >= 1 && out_ch <= TS_MAX_CHANNELS, "output channel count");

        desc.samplerate = 48000;
        desc.max_frames = TS_MAX_FRAMES;
        desc.input_channels = in_ch;
        desc.output_channels = out_ch;
        check(m->init(mem, &desc) == 0, "init 48 kHz");

        bad = desc;
        bad.samplerate = 4000;
        check(m->init(mem, &bad) != 0, "reject 4 kHz");

        check(m->init(mem, &desc) == 0, "re-init 48 kHz");
        push_defaults();
        for (i = 0; i < m->num_params; i++)
            check(m->get_param(mem, i) == m->params[i].init,
                  "default read-back");

        /* Feed a bus. The effect must pass audio. */
        for (f = 0; f < TS_MAX_FRAMES; f++)
            for (i = 0; i < in_ch; i++)
                g_fx_in[f * in_ch + i] =
                    (ts_q15_t)((f & 1u) ? 12000 : -12000);
        memset(g_fx_out, 0, sizeof g_fx_out);
        m->render_fx(mem, g_fx_in, g_fx_out, TS_MAX_FRAMES);
        for (f = 0; f < TS_MAX_FRAMES * (uint32_t)out_ch; f++) {
            int32_t a = g_fx_out[f] < 0 ? -g_fx_out[f] : g_fx_out[f];
            if ((uint32_t)a > peak) peak = (uint32_t)a;
        }
        check(peak > 100, "effect passes audio");

        /* Each parameter at min and max: bounded, no hang. */
        for (i = 0; i < m->num_params; i++) {
            m->set_param(mem, i, m->params[i].min);
            for (k = 0; k < 4; k++)
                m->render_fx(mem, g_fx_in, g_fx_out, 64);
            m->set_param(mem, i, m->params[i].max);
            for (k = 0; k < 4; k++)
                m->render_fx(mem, g_fx_in, g_fx_out, 64);
            m->reset(mem);
            m->set_param(mem, i, m->params[i].init);
        }
    } else {
        /* A synth module: no audio input, mono render(), notes and voices. */
        check(m->max_voices >= 1, "voice count");
        check(m->render && m->render_voice, "core callbacks");
        check(m->note_on && m->note_off && m->all_notes_off, "note callbacks");
        check(m->voice_on && m->voice_off && m->voice_pitch, "voice callbacks");
        check(m->pitch_bend && m->channel_pressure && m->aftertouch,
              "midi callbacks");
        check(m->gate_on && m->gate_off && m->set_tempo, "gate callbacks");
        check(m->set_env_bypass != 0, "envelope bypass");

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
        push_defaults();
        for (i = 0; i < m->num_params; i++)
            check(m->get_param(mem, i) == m->params[i].init,
                  "default read-back");

        check(render_block() == 0, "silence before note");

        m->reset(mem);
        m->note_on(mem, TS_MODULE_TEST_NOTE, 100);
        check(render_block() > 100, "note on is audible");
        m->note_off(mem, TS_MODULE_TEST_NOTE);
        check(render_until_silent(4096), "release reaches silence");

        /* Each parameter at min and max: bounded, no hang. */
        for (i = 0; i < m->num_params; i++) {
            m->set_param(mem, i, m->params[i].min);
            m->note_on(mem, TS_MODULE_TEST_NOTE, 127);
            for (j = 0; j < 4; j++) render_block();
            m->set_param(mem, i, m->params[i].max);
            for (j = 0; j < 4; j++) render_block();
            m->all_notes_off(mem);
            m->reset(mem);
            m->set_param(mem, i, m->params[i].init);
        }

        /* reset() drops sounding notes. */
        m->note_on(mem, TS_MODULE_TEST_NOTE, 127);
        render_block();
        m->reset(mem);
        check(render_block() == 0, "reset silences voices");

        /* Per-voice API used by oscillator-slot wrappers. */
        m->reset(mem);
        m->set_env_bypass(mem, 1);
        voice = m->max_voices > 3 ? 3 : (uint8_t)(m->max_voices - 1);
        m->voice_on(mem, voice, TS_MODULE_TEST_NOTE, 127);
        m->voice_pitch(mem, voice, (uint32_t)TS_MODULE_TEST_NOTE << 16);
        m->render_voice(mem, voice, g_buf, TS_MAX_FRAMES, 1);
        {
            uint32_t peak = 0, k;
            for (k = 0; k < TS_MAX_FRAMES; k++) {
                int32_t a = g_buf[k] < 0 ? -g_buf[k] : g_buf[k];
                if ((uint32_t)a > peak) peak = (uint32_t)a;
            }
            check(peak > 100, "voice render audible");
        }
        m->voice_off(mem, voice);
        m->render_voice(mem, voice, g_buf, TS_MAX_FRAMES, 1);
        {
            int silent = 1;
            uint32_t k;
            for (k = 0; k < TS_MAX_FRAMES; k++)
                if (g_buf[k] != 0) silent = 0;
            check(silent, "bypass voice off is silent");
        }
        m->set_env_bypass(mem, 0);
    }

#ifdef TS_HAVE_MODULE_TEST
    failures += ts_module_test(m, mem);
#endif

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: %s, %u params, %u voices, %u-byte instance\n",
           m->name, (unsigned)m->num_params, (unsigned)m->max_voices,
           (unsigned)m->instance_size);
    return 0;
}
