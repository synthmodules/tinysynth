/*
 * ts_hv_bridge.cpp - C entry points over hvcc's C++ context.
 *
 * hv_ids.h is generated for the module: it includes the patch's Heavy header,
 * names its constructor and carries the receiver hashes.  Nothing in this file
 * is patch-specific.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "hv_ids.h"
#include "HvHeavy.h"

#include "ts_hv_bridge.h"

extern "C" {

void *ts_hv_new(double samplerate, int pool_kb, int in_queue_kb,
                int out_queue_kb) {
    return (void *)TS_HV_NEW(samplerate, pool_kb, in_queue_kb, out_queue_kb);
}

void ts_hv_process(void *ctx, float *out, int frames) {
    if (ctx && out && frames > 0)
        hv_processInline((HeavyContextInterface *)ctx, (float *)0, out, frames);
}

int ts_hv_send_float(void *ctx, uint32_t hash, float value) {
    if (!ctx) return 0;
    return hv_sendFloatToReceiver((HeavyContextInterface *)ctx,
                                  (hv_uint32_t)hash, value) ? 1 : 0;
}

int ts_hv_send_bang(void *ctx, uint32_t hash) {
    if (!ctx) return 0;
    return hv_sendBangToReceiver((HeavyContextInterface *)ctx,
                                 (hv_uint32_t)hash) ? 1 : 0;
}

int ts_hv_send_note(void *ctx, uint32_t hash, float pitch, float velocity,
                    float channel) {
    if (!ctx) return 0;
    return hv_sendMessageToReceiverV((HeavyContextInterface *)ctx,
                                     (hv_uint32_t)hash, 0.0, "fff",
                                     (double)pitch, (double)velocity,
                                     (double)channel) ? 1 : 0;
}

int ts_hv_in_channels(void *ctx) {
    if (!ctx) return 0;
    return hv_getNumInputChannels((HeavyContextInterface *)ctx);
}

int ts_hv_out_channels(void *ctx) {
    if (!ctx) return 0;
    return hv_getNumOutputChannels((HeavyContextInterface *)ctx);
}

} /* extern "C" */
