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
#include <pthread.h>
#include <stdint.h>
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
extern void    unit_note_off(uint8_t);
extern void    unit_gate_on(uint8_t);
extern void    unit_gate_off(void);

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

/* What the host must answer.  A module that names its values gets a word in
 * what the three-character name leaves ("WAV Sqr"), or the whole column when
 * only its long form fits ("Square"); otherwise the numeric rule -- name and
 * value when the widest value still leaves room for three characters, the
 * value alone when it does not.  Written from the rule, not from the host, so
 * a change to the budget fails here. */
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

static int audible(const float *buf, uint32_t frames) {
    uint32_t i;

    for (i = 0; i < frames * 2u; i++)
        if (buf[i] > 1e-4f || buf[i] < -1e-4f) return 1;
    return 0;
}

/* More than one thread calls a unit, as the daemon's panel, MIDI and sequencer
 * callbacks do, while the audio thread renders.  The device has one core and
 * the audio thread is a deadline task, so nothing in the unit may spin or block
 * waiting for another thread: a producer that waits for a preempted holder
 * never lets it run, and the daemon's only audio thread goes with it -- every
 * track, not one.  The producers below are the three kinds the device has. */
static volatile int stress_stop;

static void *stress_producer(void *arg) {
    intptr_t which = (intptr_t)arg;

    while (!stress_stop) {
        if (which == 0) {
            unit_gate_on(100);      /* the sequencer step, every step */
            unit_gate_off();
        } else if (which == 1) {
            unit_note_on(60, 100);  /* the keyboard */
            unit_note_off(60);
        } else {
            uint8_t id = (uint8_t)(TH_SLOT_FIRST + (uint8_t)(which & 3));
            (void)unit_get_param_value(id);          /* the panel's readout */
            (void)unit_get_param_str_value(id, 0);
        }
    }
    return NULL;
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

    /* Progress reaches the log even when a later check crashes. */
    setvbuf(stdout, NULL, _IONBF, 0);

    check(unit_init(&desc) == 0, "unit_init");

    /* The list is the files found, by the name each one gives itself. */
    check(ts_host_count() == 2,
          "two loadable modules were found; the wrong-arch file was skipped");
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
        want_slot(want, sizeof want, i, &e->params[i], e->params[i].init);
        printf("P %d: %s\n", i + 1, readout(i));
        check(strlen(readout(i)) <= 8u,
              "the slot readout fits the device's eight-character column");
        check_text(readout(i), want, "the slot starts at the module's default");
    }

    /* A module with nothing to say about a slot leaves it inert. */
    if (e->num_params < TH_SLOTS)
        check_text(readout((int)e->num_params), "---",
                   "a slot the module has no parameter for is inert");

    /* The drumlogue's own keys and its sequencer send a gate, and a unit that
     * exports unit_gate_on is sent no note with a sequencer step instead (the
     * SDK says so; the note would be 0xFF otherwise).  A gate carries velocity
     * and nothing else, so this is the only event a programmed part produces:
     * if the host does not pass it to the module, the sequencer is silent
     * while MIDI keys still play.  Checked before any note_on so the sound
     * cannot be the keyboard's. */
    unit_gate_on(127);
    memset(out, 0, sizeof out);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(audible(out, TS_MAX_FRAMES), "a sequencer gate with no note is audible");
    unit_gate_off();

    /* The module is audible at its defaults, once a note is on. */
    unit_note_on(60, 127);
    memset(out, 0, sizeof out);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(audible(out, TS_MAX_FRAMES), "the hosted module is audible");

    /* A part replay lands between the UNIT push and this first block: its
     * zeros mean "nothing stored", so the module's defaults must stand. */
    unit_set_param_value(TH_UNIT_PARAM, tiny_index);
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_INIT);
    want_slot(want, sizeof want, 1, &e->params[1], e->params[1].init);
    check_text(readout(1), want, "a replayed zero keeps the module's default");
    unit_render(NULL, out, TS_MAX_FRAMES);

    /* After the first block a zero is a knob at the bottom of its travel, and
     * the bottom of the travel is the parameter's own minimum. */
    unit_set_param_value((uint8_t)(TH_SLOT_FIRST + 1), TH_SLOT_INIT);
    want_slot(want, sizeof want, 1, &e->params[1], e->params[1].min);
    check_text(readout(1), want, "after the window a zero is a knob");
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 1) == e->params[1].min,
          "the zero reached the module's own minimum");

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
    want_slot(want, sizeof want, 1, &e->params[1], e->params[1].max);
    check_text(readout(1), want, "the readout follows the knob");

    /* A slot counts the positions the device delivers.  WAVE is 0..3: mapped
     * proportionally a quarter of the dial would be one waveform, and counting
     * in sixteenths (64 units) assumed a detent moves the number by 64 -- on
     * the instrument it moves by one or two, so the value needed dozens of
     * turns to change at all.  One delivered position is one value, as one
     * detent is one value for a compiled parameter. */
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 0);   /* where it already is */
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].min,
          "a repeated position is a redraw, not a turn");
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 1);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].min + 1,
          "one delivered position moves the value by one");

    /* The panel is handed positions; the readout names the value the module was
     * given, and the module's own word for it is abbreviated to fit beside the
     * three-character name: "WAV Sqr", not "WAV Square". */
    want_slot(want, sizeof want, 0, &e->params[0], e->params[0].min + 1);
    check_text(want, "WAV Sqr", "the rule expects the word beside the name");
    check_text(readout(0), want, "the readout names the value");
    check_text(unit_get_param_str_value((uint8_t)TH_SLOT_FIRST, TH_SLOT_MAX),
               want, "the panel's own position is not where the value sits");

    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 2);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].min + 2,
          "a second position moves it again");
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 3);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) == e->params[0].max,
          "the value stops at the parameter's own maximum");
    check_text(readout(0), "WAV Sine", "the last value is the module's last word");

    /* A burst is one value per TS_HOST_TURN_UNIT of travel, and a burst past
     * the end leaves the value at the end rather than somewhere beyond it. */
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 40);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) == e->params[0].max,
          "a burst past the top stays at the maximum");
    unit_set_param_value((uint8_t)TH_SLOT_FIRST, 39);
    unit_render(NULL, out, TS_MAX_FRAMES);
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              e->params[0].max - 1,
          "one position back from past the end moves the value down by one");

    /* Three producers and the renderer at once.  This is the shape that took
     * the instrument's audio away: a key (a gate) arriving while the panel was
     * reading the unit and the audio thread was rendering. */
    {
        pthread_t th[3];
        int t, blocks = 0, sound = 0;

        stress_stop = 0;
        for (t = 0; t < 3; t++)
            (void)pthread_create(&th[t], NULL, stress_producer,
                                 (void *)(intptr_t)t);
        for (t = 0; t < 3000; t++) {
            memset(out, 0, sizeof out);
            unit_render(NULL, out, TS_MAX_FRAMES);
            if (audible(out, TS_MAX_FRAMES)) sound++;
            blocks++;
        }
        stress_stop = 1;
        for (t = 0; t < 3; t++) (void)pthread_join(th[t], NULL);

        check(blocks == 3000, "every block under the stress returned");
        check(sound > 0, "gates and notes played while three threads called "
                         "the unit");
    }

    /* Switching modules re-seeds every slot from the new file. */
    unit_set_param_value(TH_UNIT_PARAM, drums_index);
    check(unit_get_param_value(TH_UNIT_PARAM) == drums_index,
          "the UNIT knob moved to the other module");
    check_text(unit_get_param_str_value(TH_UNIT_PARAM, drums_index), "Drums",
               "the readout followed the module");
    e = ts_host_entry(drums_index);
    want_slot(want, sizeof want, 0, &e->params[0], e->params[0].init);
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
