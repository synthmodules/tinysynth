/*
 * host_test.c - drive the drumlogue host unit's public entry points.
 *
 * This is the same thing regine's dlhost does to a unit it has built: call
 * unit_init / unit_set_param_value / unit_render directly, rather than through
 * the instrument.  What it proves is that the file is found, loaded, relocated
 * and read back -- that the UNIT list is the modules' own names, that the
 * slots carry the module's parameter names and its declared defaults, that the
 * replay window keeps a fresh part's zeros from overwriting those defaults,
 * and that a knob change reaches the module's own get_param().
 *
 * Built for armhf and run under qemu: the loader only accepts ARM modules, and
 * the verdict on the instrument is still a manual run (qemu cannot see a stale
 * instruction cache, which is exactly what __builtin___clear_cache is for
 * here).
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdio.h>
#include <string.h>

#include "drumlogue_unit.h"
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
extern void    unit_note_on(uint8_t, uint8_t);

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

/* The slot's readout at the position the unit is holding.  A panel does
 * exactly this: unit_get_param_value() then unit_get_param_str_value(). */
static const char *readout(int slot) {
    uint8_t id = (uint8_t)(TH_SLOT_FIRST + slot);
    return unit_get_param_str_value(id, unit_get_param_value(id));
}

static int audible(const float *buf, uint32_t frames) {
    uint32_t i;

    for (i = 0; i < frames * 2u; i++)
        if (buf[i] > 1e-4f || buf[i] < -1e-4f) return 1;
    return 0;
}

int main(void) {
    unit_runtime_desc_t desc;
    const ts_host_entry_t *e;
    float out[TS_MAX_FRAMES * 2];
    char want[64];
    int tiny_index = -1, drums_index = -1, i;

    memset(&desc, 0, sizeof desc);
    desc.target = unit_header.target;
    desc.api = unit_header.api;
    desc.samplerate = 48000;
    desc.output_channels = 2;

    check(unit_init(&desc) == 0, "unit_init");

    /* The list is the files found, by the name each one gives itself. */
    check(ts_host_count() == 2, "two .synthmodule files were scanned");
    for (i = 0; i < ts_host_count(); i++) {
        const ts_host_entry_t *entry = ts_host_entry(i);

        printf("UNIT %d: %s (%u params)\n", i, entry->name,
               (unsigned)entry->num_params);
        if (strcmp(entry->name, "Tiny") == 0) tiny_index = i;
        if (strcmp(entry->name, "Drums") == 0) drums_index = i;
    }
    check(tiny_index >= 0, "the Tiny module is in the list");
    check(drums_index >= 0, "the Drums module is in the list");
    if (tiny_index < 0) return 1;

    /* Select Tiny by the UNIT knob and read it back. */
    unit_set_param_value(TH_UNIT_PARAM, tiny_index);
    check(unit_get_param_value(TH_UNIT_PARAM) == tiny_index,
          "the UNIT knob reads back the selection");
    check_text(unit_get_param_str_value(TH_UNIT_PARAM, tiny_index), "Tiny",
               "the UNIT readout is the module's name");

    e = ts_host_entry(tiny_index);
    check(e != NULL, "the selected entry exists");
    if (!e) return 1;

    /* Every slot names its parameter and shows the module's declared default,
     * not the bottom of the knob's travel.  This is what a fresh part stores. */
    for (i = 0; i < (int)e->num_params && i < TH_SLOTS; i++) {
        snprintf(want, sizeof want, "%s %d", e->params[i].name,
                 (int)e->params[i].init);
        printf("P %d: %s\n", i + 1, readout(i));
        check(strncmp(readout(i), e->params[i].name,
                      strlen(e->params[i].name)) == 0,
              "the slot readout starts with the module's parameter name");
        check_text(readout(i), want, "the slot starts at the module's default");
    }

    /* A module with nothing to say about a slot leaves it inert. */
    if (e->num_params < TH_SLOTS)
        check_text(readout((int)e->num_params), "---",
                   "a slot the module has no parameter for is inert");

    /* The module is audible at its defaults, once a note is on. */
    unit_note_on(60, 127);
    memset(out, 0, sizeof out);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(audible(out, TS_MAX_FRAMES), "the hosted module is audible");

    /* A part replay lands between the UNIT push and this first block: its
     * zeros mean "nothing stored", so the module's defaults must stand. */
    unit_set_param_value(TH_UNIT_PARAM, tiny_index);
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_INIT);
    snprintf(want, sizeof want, "%s %d", e->params[1].name,
             (int)e->params[1].init);
    check_text(readout(1), want, "a replayed zero keeps the module's default");
    unit_render(NULL, out, TS_MAX_FRAMES);

    /* After the first block a zero is a knob at the bottom of its travel. */
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_INIT);
    snprintf(want, sizeof want, "%s %d", e->params[1].name,
             (int)e->params[1].min);
    check_text(readout(1), want, "after the window a zero is a knob");

    /* A knob change reaches the loaded module, on the render thread. */
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_MAX);
    check(unit_get_param_value(TH_SLOT_FIRST + 1) == TH_SLOT_MAX,
          "the knob position reads back");
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module() != NULL && ts_host_instance() != NULL,
          "a module is loaded");
    check(ts_host_module()->get_param(ts_host_instance(), 1) ==
              e->params[1].max,
          "the knob reached the module's own parameter");

    /* The readout follows the knob. */
    snprintf(want, sizeof want, "%s %d", e->params[1].name,
             (int)e->params[1].max);
    check_text(readout(1), want, "the readout follows the knob");

    /* Switching modules re-seeds every slot from the new file. */
    unit_set_param_value(TH_UNIT_PARAM, drums_index);
    check(unit_get_param_value(TH_UNIT_PARAM) == drums_index,
          "the UNIT knob moved to the other module");
    check_text(unit_get_param_str_value(TH_UNIT_PARAM, drums_index), "Drums",
               "the readout followed the module");
    e = ts_host_entry(drums_index);
    snprintf(want, sizeof want, "%s %d", e->params[0].name,
             (int)e->params[0].init);
    check_text(readout(0), want, "the new module's defaults are seeded");

    unit_teardown();
    check(ts_host_module() == NULL, "teardown unloads the module");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: the drumlogue host unit loads and drives a .synthmodule\n");
    return 0;
}
