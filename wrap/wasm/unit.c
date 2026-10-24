/*
 * unit.c - wasm32 adapter for a tinysynth module.
 *
 * The module owns this whole instance: a host creates one wasm instance per
 * playing module (a second instance is a second, independent module).  There
 * is no allocator: the instance memory and the output buffer are static, and
 * the host learns their offsets from ts_wasm_info_ptr().
 *
 * The file is linked with either a hand-written module.c or the hvcc shim;
 * ts_module() is the only thing it needs from the engine.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>

#include "tinysynth.h"
#include "ts_wasm.h"

static uint8_t       ts_wasm_mem[TS_MAX_INSTANCE_BYTES] __attribute__((aligned(8)));
static ts_q15_t      ts_wasm_audio[TS_MAX_FRAMES];
static ts_wasm_param_t ts_wasm_params[TS_MAX_PARAMS];
static ts_wasm_info_t  ts_wasm_desc;

static const ts_module_t *ts_wasm_mod;
static uint32_t ts_wasm_frames = TS_MAX_FRAMES;
static int      ts_wasm_ready;

static uint32_t ts_wasm_off(const void *p) {
    return (uint32_t)(uintptr_t)p;
}

static void ts_wasm_zero(void *p, uint32_t n) {
    volatile unsigned char *d = (volatile unsigned char *)p;
    while (n--) *d++ = 0;
}

static void ts_wasm_build_info(void) {
    const ts_module_t *m;
    uint32_t i, n;

    if (ts_wasm_mod) return;
    m = ts_module();
    if (!m) return;
    ts_wasm_mod = m;

    ts_wasm_zero(&ts_wasm_desc, (uint32_t)sizeof(ts_wasm_desc));
    ts_wasm_desc.magic        = TS_WASM_MAGIC;
    ts_wasm_desc.abi_version  = TS_WASM_ABI_VERSION;
    ts_wasm_desc.struct_size  = (uint32_t)sizeof(ts_wasm_desc);
    ts_wasm_desc.name         = m->name ? ts_wasm_off(m->name) : 0u;
    ts_wasm_desc.num_params   = m->num_params;
    ts_wasm_desc.max_voices   = m->max_voices;
    ts_wasm_desc.max_frames   = m->max_frames && m->max_frames < TS_MAX_FRAMES
                                ? m->max_frames : TS_MAX_FRAMES;
    ts_wasm_desc.instance_size = m->instance_size;
    ts_wasm_desc.params       = ts_wasm_off(ts_wasm_params);
    ts_wasm_desc.audio        = ts_wasm_off(ts_wasm_audio);
    ts_wasm_desc.audio_frames = TS_MAX_FRAMES;

    n = m->num_params;
    if (n > TS_MAX_PARAMS) n = TS_MAX_PARAMS;
    ts_wasm_desc.num_params = n;
    for (i = 0; i < n; i++) {
        const ts_param_t *p = &m->params[i];
        ts_wasm_params[i].min    = p->min;
        ts_wasm_params[i].max    = p->max;
        ts_wasm_params[i].center = p->center;
        ts_wasm_params[i].init   = p->init;
        ts_wasm_params[i].type   = p->type;
        ts_wasm_params[i].name   = p->name ? ts_wasm_off(p->name) : 0u;
    }
}

uint32_t ts_wasm_info_ptr(void) {
    ts_wasm_build_info();
    return ts_wasm_off(&ts_wasm_desc);
}

int32_t ts_wasm_init(uint32_t samplerate, uint32_t max_frames) {
    ts_desc_t d;
    uint32_t i;

    ts_wasm_build_info();
    if (!ts_wasm_mod || !ts_wasm_mod->init) return -1;
    /* The wasm entry points expose mono render() only. They cannot carry an
     * effect input bus. Refuse the module. */
    if (TS_MODULE_HAS_RENDER_FX(ts_wasm_mod)) return -1;
    if (ts_wasm_mod->instance_size == 0u ||
        ts_wasm_mod->instance_size > sizeof(ts_wasm_mem)) return -1;

    if (max_frames == 0u || max_frames > TS_MAX_FRAMES)
        max_frames = TS_MAX_FRAMES;
    if (ts_wasm_mod->max_frames && max_frames > ts_wasm_mod->max_frames)
        max_frames = ts_wasm_mod->max_frames;

    ts_wasm_zero(ts_wasm_mem, (uint32_t)sizeof(ts_wasm_mem));
    d.samplerate      = samplerate;
    d.max_frames      = (uint16_t)max_frames;
    d.input_channels  = 0;
    d.output_channels = 1;
    ts_wasm_ready = 0;
    if (ts_wasm_mod->init(ts_wasm_mem, &d) != 0) return -1;

    for (i = 0; i < ts_wasm_mod->num_params && i < TS_MAX_PARAMS; i++)
        if (ts_wasm_mod->set_param)
            ts_wasm_mod->set_param(ts_wasm_mem, (uint8_t)i,
                                   ts_wasm_mod->params[i].init);

    ts_wasm_frames = max_frames;
    ts_wasm_ready = 1;
    return 0;
}

void ts_wasm_reset(void) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->reset)
        ts_wasm_mod->reset(ts_wasm_mem);
}

void ts_wasm_render(uint32_t frames) {
    if (!ts_wasm_ready || !ts_wasm_mod || !ts_wasm_mod->render) return;
    if (frames > ts_wasm_frames) frames = ts_wasm_frames;
    ts_wasm_mod->render(ts_wasm_mem, ts_wasm_audio, frames);
}

void ts_wasm_set_param(uint32_t id, int32_t value) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->set_param &&
        id < ts_wasm_mod->num_params)
        ts_wasm_mod->set_param(ts_wasm_mem, (uint8_t)id, value);
}

int32_t ts_wasm_get_param(uint32_t id) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->get_param &&
        id < ts_wasm_mod->num_params)
        return ts_wasm_mod->get_param(ts_wasm_mem, (uint8_t)id);
    return 0;
}

void ts_wasm_note_on(uint32_t note, uint32_t velocity) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->note_on)
        ts_wasm_mod->note_on(ts_wasm_mem, (uint8_t)note, (uint8_t)velocity);
}

void ts_wasm_note_off(uint32_t note) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->note_off)
        ts_wasm_mod->note_off(ts_wasm_mem, (uint8_t)note);
}

void ts_wasm_all_notes_off(void) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->all_notes_off)
        ts_wasm_mod->all_notes_off(ts_wasm_mem);
}

void ts_wasm_voice_on(uint32_t voice, uint32_t note, uint32_t velocity) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->voice_on)
        ts_wasm_mod->voice_on(ts_wasm_mem, (uint8_t)voice, (uint8_t)note,
                              (uint8_t)velocity);
}

void ts_wasm_voice_off(uint32_t voice) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->voice_off)
        ts_wasm_mod->voice_off(ts_wasm_mem, (uint8_t)voice);
}

void ts_wasm_voice_pitch(uint32_t voice, uint32_t note_q16) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->voice_pitch)
        ts_wasm_mod->voice_pitch(ts_wasm_mem, (uint8_t)voice, note_q16);
}

void ts_wasm_pitch_bend(uint32_t bend) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->pitch_bend)
        ts_wasm_mod->pitch_bend(ts_wasm_mem, (uint16_t)bend);
}

void ts_wasm_channel_pressure(uint32_t pressure) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->channel_pressure)
        ts_wasm_mod->channel_pressure(ts_wasm_mem, (uint8_t)pressure);
}

void ts_wasm_aftertouch(uint32_t note, uint32_t pressure) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->aftertouch)
        ts_wasm_mod->aftertouch(ts_wasm_mem, (uint8_t)note, (uint8_t)pressure);
}

void ts_wasm_gate_on(uint32_t velocity) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->gate_on)
        ts_wasm_mod->gate_on(ts_wasm_mem, (uint8_t)velocity);
}

void ts_wasm_gate_off(void) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->gate_off)
        ts_wasm_mod->gate_off(ts_wasm_mem);
}

void ts_wasm_set_tempo(uint32_t tempo) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->set_tempo)
        ts_wasm_mod->set_tempo(ts_wasm_mem, tempo);
}

void ts_wasm_set_env_bypass(uint32_t bypass) {
    if (ts_wasm_ready && ts_wasm_mod && ts_wasm_mod->set_env_bypass)
        ts_wasm_mod->set_env_bypass(ts_wasm_mem, bypass ? 1u : 0u);
}

uint32_t ts_wasm_param_str(uint32_t id, int32_t value, uint32_t width) {
    const char *s;

    if (!ts_wasm_ready || !ts_wasm_mod || !TS_MODULE_HAS_PARAM_STR(ts_wasm_mod))
        return 0u;
    if (id >= ts_wasm_mod->num_params) return 0u;
    if (width > 255u) width = 255u;
    s = ts_wasm_mod->param_str((uint8_t)id, value, (uint8_t)width);
    return s ? ts_wasm_off(s) : 0u;
}
