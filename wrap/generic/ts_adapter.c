/*
 * ts_adapter.c - compile-in adapter.  See ts_adapter.h.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "ts_adapter.h"

int ts_adapter_init(ts_adapter_t *a, uint32_t samplerate) {
    ts_desc_t d;
    uint8_t i;

    if (!a || samplerate == 0u) return -1;
    a->mod  = 0;
    a->inst = 0;
    a->mod = ts_module();
    if (!a->mod || !a->mod->init) return -1;
    if (a->mod->instance_size > sizeof(a->mem)) return -1;

    a->inst = a->mem;
    d.samplerate      = samplerate;
    d.max_frames      = (uint16_t)TS_MAX_FRAMES;
    d.input_channels  = 0;
    d.output_channels = 2;
    if (a->mod->init(a->inst, &d) != 0) return -1;

    for (i = 0; i < a->mod->num_params; i++)
        a->mod->set_param(a->inst, i, a->mod->params[i].init);
    return 0;
}

void ts_adapter_reset(ts_adapter_t *a) {
    if (a && a->mod && a->mod->reset) a->mod->reset(a->inst);
}

void ts_adapter_render_q15(ts_adapter_t *a, ts_q15_t *out, uint32_t frames) {
    uint32_t n;
    if (!a || !a->mod || !out) return;
    while (frames) {
        n = frames > TS_MAX_FRAMES ? TS_MAX_FRAMES : frames;
        a->mod->render(a->inst, a->scratch, n);
        for (uint32_t i = 0; i < n; i++) out[i] = a->scratch[i];
        out += n;
        frames -= n;
    }
}

void ts_adapter_render_stereo(ts_adapter_t *a, float *out, uint32_t frames) {
    uint32_t n;
    if (!a || !a->mod || !out) return;
    while (frames) {
        n = frames > TS_MAX_FRAMES ? TS_MAX_FRAMES : frames;
        a->mod->render(a->inst, a->scratch, n);
        for (uint32_t i = 0; i < n; i++) {
            float v = (float)a->scratch[i] * (1.0f / 32768.0f);
            out[i * 2u]      = v;
            out[i * 2u + 1u] = v;
        }
        out += n * 2u;
        frames -= n;
    }
}

void ts_adapter_set_param(ts_adapter_t *a, uint8_t id, int32_t value) {
    if (a && a->mod && id < a->mod->num_params)
        a->mod->set_param(a->inst, id, value);
}

void ts_adapter_note_on(ts_adapter_t *a, uint8_t note, uint8_t velocity) {
    if (a && a->mod) a->mod->note_on(a->inst, note, velocity);
}

void ts_adapter_note_off(ts_adapter_t *a, uint8_t note) {
    if (a && a->mod) a->mod->note_off(a->inst, note);
}

void ts_adapter_all_notes_off(ts_adapter_t *a) {
    if (a && a->mod) a->mod->all_notes_off(a->inst);
}

void ts_adapter_pitch_bend(ts_adapter_t *a, uint16_t bend) {
    if (a && a->mod) a->mod->pitch_bend(a->inst, bend);
}
