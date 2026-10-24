/*
 * host_test_mk2.c - drive the microKORG2 host unit's public entry points.
 *
 * The microKORG2 half differs from the drumlogue in exactly one place worth
 * testing: the audio path renders one module voice per runtime lane, from the
 * trigger/pitch context.  This harness supplies that context, triggers lane 0,
 * and checks that lane 0 carries the module and the other seven stay silent.
 *
 * Built for armhf and run under qemu, like the drumlogue harness.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdio.h>
#include <string.h>

#include "microkorg2_unit.h"
#include "tinysynth.h"
#include "ts_host.h"
#include "tshost_layout.h"

extern const unit_header_t unit_header;
extern int8_t  unit_init(const unit_runtime_desc_t *);
extern void    unit_teardown(void);
extern void    unit_render(const float *, float *, uint32_t);
extern void    unit_set_param_value(uint8_t, int32_t);
extern int32_t unit_get_param_value(uint8_t);
extern const char *unit_get_param_str_value(uint8_t, int32_t);

/* 8 lanes over two groups of four, packed at stride 4: the maximum index the
 * unit can write is 2047 at 256 frames. */
#define FRAMES 256
#define FLOATS (FRAMES * 8)

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static void check_text(const char *got, const char *want, const char *what) {
    if (!got || strcmp(got, want) != 0) {
        fprintf(stderr, "FAIL: %s: got \"%s\", want \"%s\"\n",
                what, got ? got : "(null)", want);
        failures++;
    }
}

static const char *readout(int slot) {
    uint8_t id = (uint8_t)(TH_SLOT_FIRST + slot);
    return unit_get_param_str_value(id, unit_get_param_value(id));
}

/* What the host must answer.  A module that names its values gets a word in
 * what the three-character name leaves ("WAV Sqr"), or the whole column when
 * only its long form fits; otherwise the numeric rule.  Written from the rule,
 * not from the host, so a change to either fails here. */
static void want_slot(char *out, size_t size, int id, const ts_host_param_t *p,
                      int32_t value) {
    const ts_module_t *m = ts_host_module();
    const char *words;
    char   name[4];
    size_t n;
    int    wmin = snprintf(NULL, 0, "%d", (int)p->min);
    int    wmax = snprintf(NULL, 0, "%d", (int)p->max);
    int    widest = wmin > wmax ? wmin : wmax;

    snprintf(name, sizeof name, "%.3s", p->name);
    n = strlen(name);
    while (n > 0u && name[n - 1u] == ' ') name[--n] = '\0';

    if (m != NULL && TS_MODULE_HAS_PARAM_STR(m)) {
        words = m->param_str((uint8_t)id, value,
                             (uint8_t)(8u - (n != 0u ? n + 1u : 0u)));
        if (words != NULL && words[0] != '\0' && n != 0u) {
            snprintf(out, size, "%s %s", name, words);
            return;
        }
        words = m->param_str((uint8_t)id, value, 8u);
        if (words != NULL && words[0] != '\0') {
            snprintf(out, size, "%s", words);
            return;
        }
    }

    if (widest + 1 + 3 > 8 || n == 0u) {
        snprintf(out, size, "%d", (int)value);
        return;
    }
    snprintf(out, size, "%s %d", name, (int)value);
}

static int lane_loud(const float *buf, uint32_t lane) {
    uint32_t n;

    for (n = 0; n < FRAMES; n++)
        if (buf[n * 4u + lane] > 1e-4f || buf[n * 4u + lane] < -1e-4f)
            return 1;
    return 0;
}

int main(void) {
    static unit_runtime_osc_context_t ctx;
    unit_runtime_desc_t desc;
    const ts_host_entry_t *e;
    static float out[FLOATS];
    char want[64];
    int tiny_index = -1, i;

    memset(&desc, 0, sizeof desc);
    desc.target = unit_header.target;
    desc.api = unit_header.api;
    desc.samplerate = 48000;
    desc.frames_per_buffer = FRAMES;
    desc.input_channels = 0;
    desc.output_channels = 8;
    desc.hooks.runtime_context = &ctx;

    check(unit_init(&desc) == 0, "unit_init");
    check(ts_host_count() == 2,
          "two loadable modules were found; the wrong-arch file was skipped");
    for (i = 0; i < ts_host_count(); i++) {
        const ts_host_entry_t *entry = ts_host_entry(i);

        printf("UNIT %d: %s (%u params)\n", i, entry->name,
               (unsigned)entry->num_params);
        if (strcmp(entry->name, "Tiny") == 0) tiny_index = i;
    }
    check(tiny_index >= 0, "the Tiny module is in the list");
    if (tiny_index < 0) return 1;

    unit_set_param_value(TH_UNIT_PARAM, tiny_index);
    check(unit_get_param_value(TH_UNIT_PARAM) == tiny_index,
          "the UNIT knob reads back the selection");
    check_text(unit_get_param_str_value(TH_UNIT_PARAM, tiny_index), "Tiny",
               "the UNIT readout is the module's name");

    e = ts_host_entry(tiny_index);
    for (i = 0; i < (int)e->num_params && i < TH_SLOTS; i++) {
        want_slot(want, sizeof want, i, &e->params[i], e->params[i].init);
        printf("P %d: %s\n", i + 1, readout(i));
        check_text(readout(i), want, "the slot starts at the module's default");
    }

    /* One lane triggered: it carries the module, the other lanes are quiet. */
    memset(&ctx, 0, sizeof ctx);
    ctx.voiceLimit = 8;
    ctx.voiceOffset = 0;
    ctx.bufferOffset = 0;
    ctx.outputStride = 4;
    ctx.pitch[0] = 60.0f;
    ctx.trigger = 1;

    memset(out, 0, sizeof out);
    unit_render(NULL, out, FRAMES);
    check(lane_loud(out, 0), "the triggered lane carries the module");
    check(!lane_loud(out, 1), "an untriggered lane stays silent");
    check(!lane_loud(out + FRAMES * 4, 0), "the second group stays silent");

    /* The knob reaches the module's own parameter on the render thread. */
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_MAX);
    unit_render(NULL, out, FRAMES);
    check(ts_host_module() != NULL && ts_host_instance() != NULL,
          "a module is loaded");
    check(ts_host_module()->get_param(ts_host_instance(), 1) ==
              e->params[1].max,
          "the knob reached the module's own parameter");

    /* A delivered position counts as a turn on this knob scale too (0..1023):
     * one position is one value, whatever the dial's range, so the encoder
     * does not have to be turned a quarter of its travel to change WAVE at
     * all.  The readout names the value the module was given -- and the module
     * abbreviates its own word to fit beside the name. */
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 0);   /* where it already is */
    unit_render(NULL, out, FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].min,
          "a repeated position is a redraw, not a turn");
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 1);
    unit_render(NULL, out, FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].min + 1,
          "one delivered position moves the value by one");
    want_slot(want, sizeof want, 0, &e->params[0], e->params[0].min + 1);
    check_text(want, "WAV Sqr", "the rule expects the word beside the name");
    check_text(unit_get_param_str_value((uint8_t)TH_SLOT_FIRST, TH_SLOT_MAX),
               want, "the readout names the value, not the panel's position");

    unit_teardown();
    check(ts_host_module() == NULL, "teardown unloads the module");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: the microKORG2 host unit loads and drives a .synthmodule\n");
    return 0;
}
