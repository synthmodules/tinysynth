/*
 * ts_hv_bridge.h - the C face of an hvcc context.
 *
 * hvcc's C target generates a C++ context.  This bridge keeps the module shim
 * (ts_hv_module.c) in plain C and confines the C++ to the generated tree and
 * one small translation unit.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_HV_BRIDGE_H
#define TS_HV_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void *ts_hv_new(double samplerate, int pool_kb, int in_queue_kb,
                int out_queue_kb);
void  ts_hv_process(void *ctx, float *out, int frames);
/* 0 when Heavy's input queue is full: the caller must retry next block. */
int   ts_hv_send_float(void *ctx, uint32_t hash, float value);
int   ts_hv_send_bang(void *ctx, uint32_t hash);
/* A three-element [pitch, velocity, channel] message, which is what hvcc's
 * __hv_notein receiver reads.  Velocity 0 is a note-off. */
int   ts_hv_send_note(void *ctx, uint32_t hash, float pitch, float velocity,
                      float channel);
/* The shim's scratch buffer is one TS_MAX_FRAMES mono frame long. */
int   ts_hv_in_channels(void *ctx);
int   ts_hv_out_channels(void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* TS_HV_BRIDGE_H */
