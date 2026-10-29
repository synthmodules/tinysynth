/*
 * ts_wasm.h - the portable WebAssembly face of a tinysynth module.
 *
 * A module is compiled to wasm32 with no imports: no WASI, no libc, no
 * allocator, no host callbacks.  The host reads one descriptor out of linear
 * memory and calls the exported functions; audio stays in Q15.
 *
 * This is deliberately not a pointer to ts_module_t.  The vtable's function
 * pointers are wasm table indices, and its char pointers are linear-memory
 * offsets, so a host cannot use the struct as it stands.  The descriptor
 * below is the pointer-free projection a host can read.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_WASM_H
#define TS_WASM_H

#include <stdint.h>

#include "tinysynth.h"

#define TS_WASM_MAGIC       0x4D575354u  /* "TSWM", little-endian */
#define TS_WASM_ABI_VERSION 0x00010000u

typedef struct ts_wasm_param {
    int32_t  min;
    int32_t  max;
    int32_t  center;
    int32_t  init;
    uint32_t type;
    uint32_t name;          /* linear-memory offset of a NUL-terminated string */
} ts_wasm_param_t;

typedef struct ts_wasm_info {
    uint32_t magic;         /* TS_WASM_MAGIC */
    uint32_t abi_version;   /* TS_WASM_ABI_VERSION */
    uint32_t struct_size;   /* sizeof(ts_wasm_info_t) */
    uint32_t name;          /* linear-memory offset */
    uint32_t num_params;
    uint32_t max_voices;
    uint32_t max_frames;
    uint32_t instance_size;
    uint32_t params;        /* offset of ts_wasm_param_t[num_params] */
    uint32_t audio;         /* offset of int16_t[audio_frames] */
    uint32_t audio_frames;
    uint32_t reserved;
} ts_wasm_info_t;

/*
 * Exports.  All pointers are linear-memory offsets, never host pointers; a
 * host must validate them against its view of the memory before following
 * them.  init() applies every parameter's declared default.
 */
uint32_t ts_wasm_info_ptr(void);
int32_t  ts_wasm_init(uint32_t samplerate, uint32_t max_frames);
void     ts_wasm_reset(void);
void     ts_wasm_render(uint32_t frames);
void     ts_wasm_set_param(uint32_t id, int32_t value);
int32_t  ts_wasm_get_param(uint32_t id);
void     ts_wasm_note_on(uint32_t note, uint32_t velocity);
void     ts_wasm_note_off(uint32_t note);
void     ts_wasm_all_notes_off(void);
void     ts_wasm_voice_on(uint32_t voice, uint32_t note, uint32_t velocity);
void     ts_wasm_voice_off(uint32_t voice);
void     ts_wasm_voice_pitch(uint32_t voice, uint32_t note_q16);
void     ts_wasm_pitch_bend(uint32_t bend);
void     ts_wasm_channel_pressure(uint32_t pressure);
void     ts_wasm_aftertouch(uint32_t note, uint32_t pressure);
void     ts_wasm_gate_on(uint32_t velocity);
void     ts_wasm_gate_off(void);
void     ts_wasm_set_tempo(uint32_t tempo);
void     ts_wasm_set_env_bypass(uint32_t bypass);
uint32_t ts_wasm_param_str(uint32_t id, int32_t value, uint32_t width);

#endif /* TS_WASM_H */
