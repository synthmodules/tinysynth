/*
 * modules/drive/module.c - reference effect module.
 *
 * Stereo drive: pre-gain, soft knee, one-pole tone and dry/wet. It is the
 * first module with an audio input, so it shows the port ABI:
 *
 *   - in_channels and out_channels are 2. render_fx() reads and writes
 *     interleaved Q15.
 *   - render() is NULL. That is the zero-input case. A host must not treat
 *     this module as a synth module.
 *   - No notes, voices, gates or tempo. Those belong to the synth module
 *     before it.
 *
 * All integer. DRIVE is Q15 pre-gain. Above quarter scale, the soft knee
 * reduces the remaining range by four. TONE is the one-pole low-pass
 * coefficient. The pre-gain product uses int64; the others fit int32.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_dsp.h"

static const ts_param_t ts_params[TS_P_COUNT] = {
    TS_MODULE_PARAMS(TS_ROW_ONE)
};

struct ts_drive {
    uint32_t sr;
    int16_t  param[TS_P_COUNT];
    int32_t  gain;   /* Q15 pre-gain, 1.0 ... about 8.0 */
    int32_t  tone;   /* Q15 one-pole coefficient */
    int32_t  mix;    /* Q15 wet amount */
    int32_t  lp[TS_MAX_CHANNELS];
};

typedef char ts_instance_fits[
    (sizeof(struct ts_drive) <= TS_MAX_INSTANCE_BYTES) ? 1 : -1];

/* ------------------------------------------------------------------ params */

static void ts_recalc(struct ts_drive *s, uint8_t id) {
    switch (id) {
    case TS_P_DRIVE:
        s->gain = 32768 + (int32_t)s->param[TS_P_DRIVE] * 1808;
        break;
    case TS_P_TONE:
        s->tone = 512 + (int32_t)s->param[TS_P_TONE] * 240;
        break;
    case TS_P_MIX:
        s->mix = (int32_t)s->param[TS_P_MIX] * 258;
        break;
    default:
        break;
    }
}

static void ts_set_param_impl(void *self, uint8_t id, int32_t value) {
    struct ts_drive *s = (struct ts_drive *)self;
    if (!s || id >= TS_P_COUNT) return;
    value = ts_clamp(value, ts_params[id].min, ts_params[id].max);
    s->param[id] = (int16_t)value;
    ts_recalc(s, id);
}

static int32_t ts_get_param_impl(void *self, uint8_t id) {
    struct ts_drive *s = (struct ts_drive *)self;
    return (s && id < TS_P_COUNT) ? s->param[id] : 0;
}

/* ---------------------------------------------------------------- public API */

static int8_t ts_init_impl(void *self, const ts_desc_t *desc) {
    struct ts_drive *s = (struct ts_drive *)self;
    uint8_t i;

    if (!s || !desc) return -1;
    if (desc->samplerate < 8000u || desc->samplerate > 192000u) return -1;
    /* Every logue effect target is stereo in and out. */
    if (desc->input_channels != TS_MAX_CHANNELS ||
        desc->output_channels != TS_MAX_CHANNELS)
        return -1;

    ts_zero(s, sizeof *s);
    s->sr = desc->samplerate;
    for (i = 0; i < TS_P_COUNT; i++) {
        s->param[i] = ts_params[i].init;
        ts_recalc(s, i);
    }
    return 0;
}

static void ts_reset_impl(void *self) {
    struct ts_drive *s = (struct ts_drive *)self;
    uint8_t ch;

    if (!s) return;
    for (ch = 0; ch < TS_MAX_CHANNELS; ch++) s->lp[ch] = 0;
}

/* Quarter-scale soft knee, then a hard stop. No divide. */
static int32_t ts_saturate(int32_t x) {
    if (x > 16384)
        x = 16384 + ((x - 16384) >> 2);
    else if (x < -16384)
        x = -16384 + ((x + 16384) >> 2);
    return ts_clamp(x, -32768, 32767);
}

static void ts_render_fx_impl(void *self, const ts_q15_t *in, ts_q15_t *out,
                              uint32_t frames) {
    struct ts_drive *s = (struct ts_drive *)self;
    uint32_t f;
    uint8_t ch;

    if (!s || !in || !out) return;
    for (f = 0; f < frames; f++) {
        for (ch = 0; ch < TS_MAX_CHANNELS; ch++) {
            int32_t dry = in[f * TS_MAX_CHANNELS + ch];
            int32_t x;
            int32_t wet;

            x = (int32_t)(((int64_t)dry * s->gain) >> 15);
            x = ts_saturate(x);

            s->lp[ch] += ((x - s->lp[ch]) * s->tone) >> 15;
            wet = ts_clamp(s->lp[ch], -32768, 32767);

            out[f * TS_MAX_CHANNELS + ch] =
                (ts_q15_t)ts_clamp(dry + (((wet - dry) * s->mix) >> 15),
                                   -32768, 32767);
        }
    }
}

static const ts_module_t ts_module_desc = {
    TS_ABI_VERSION,
    (uint32_t)sizeof(ts_module_t),
    TS_MODULE_NAME,
    (uint8_t)TS_P_COUNT,
    0,                            /* no voices: the synth module has the notes */
    (uint16_t)TS_MAX_FRAMES,
    ts_params,
    (uint32_t)sizeof(struct ts_drive),
    ts_init_impl,
    ts_reset_impl,
    NULL,                         /* render: no zero-input path */
    NULL,                         /* render_voice */
    ts_set_param_impl,
    ts_get_param_impl,
    NULL,                         /* note_on */
    NULL,                         /* note_off */
    NULL,                         /* all_notes_off */
    NULL,                         /* voice_on */
    NULL,                         /* voice_off */
    NULL,                         /* voice_pitch */
    NULL,                         /* pitch_bend */
    NULL,                         /* channel_pressure */
    NULL,                         /* aftertouch */
    NULL,                         /* gate_on */
    NULL,                         /* gate_off */
    NULL,                         /* set_tempo */
    NULL,                         /* set_env_bypass */
    ts_param_value_str,
    (uint8_t)TS_MAX_CHANNELS,     /* in_channels */
    (uint8_t)TS_MAX_CHANNELS,     /* out_channels */
    ts_render_fx_impl,
    0u,                           /* fx_scratch_bytes */
    NULL                          /* set_scratch */
};

TS_EXPORT const ts_module_t *ts_module(void) {
    return &ts_module_desc;
}
