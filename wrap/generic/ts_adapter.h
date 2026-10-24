/*
 * ts_adapter.h - compile-in adapter for platforms without a loader.
 *
 * Use this when the synth is linked into the platform binary (Schwung/Move,
 * a Blackfin DSP build, a bare-metal host).  It owns the static instance and
 * exposes plain C entry points; fill in the platform's own callbacks around
 * them.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_ADAPTER_H
#define TS_ADAPTER_H

#include "tinysynth.h"

typedef struct {
    const ts_module_t *mod;
    void              *inst;
    ts_q15_t           scratch[TS_MAX_FRAMES];
    uint8_t            mem[TS_MAX_INSTANCE_BYTES];
} ts_adapter_t;

/* Returns 0 on success. */
int  ts_adapter_init(ts_adapter_t *a, uint32_t samplerate);
void ts_adapter_reset(ts_adapter_t *a);

/* Mono Q15, all voices mixed. */
void ts_adapter_render_q15(ts_adapter_t *a, ts_q15_t *out, uint32_t frames);
/* Interleaved stereo float, -1..+1. */
void ts_adapter_render_stereo(ts_adapter_t *a, float *out, uint32_t frames);

void ts_adapter_set_param(ts_adapter_t *a, uint8_t id, int32_t value);
void ts_adapter_note_on(ts_adapter_t *a, uint8_t note, uint8_t velocity);
void ts_adapter_note_off(ts_adapter_t *a, uint8_t note);
void ts_adapter_all_notes_off(ts_adapter_t *a);
void ts_adapter_pitch_bend(ts_adapter_t *a, uint16_t bend);

#endif /* TS_ADAPTER_H */
