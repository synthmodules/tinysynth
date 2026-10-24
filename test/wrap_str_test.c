/*
 * test/wrap_str_test.c - the readout strings the logue wrappers return.
 *
 * Built twice by `make strcheck`: once against wrap/drumlogue/unit.c and once
 * against wrap/microkorg2/unit.c.  The two wrappers export the same symbols,
 * so they cannot share a binary; this source builds the descriptor for
 * whichever one is compiled in.
 *
 * unit_get_param_str_value() is what the panel draws where the value goes:
 * the string REPLACES the number, and the knob's name is drawn from the
 * unit_header row beside it.  So the answer is the value alone -- "64",
 * "Saw" -- and the name must be in the header, which is generated from the
 * module's config.h.  Repeating the name here printed it twice on the panel.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_readout.h"

#ifdef TS_WRAP_MK2
#include "microkorg2_unit.h"
#else
#include "drumlogue_unit.h"
#endif

extern const unit_header_t unit_header;
extern int8_t  unit_init(const unit_runtime_desc_t *desc);
extern void    unit_teardown(void);
extern void    unit_set_param_value(uint8_t id, int32_t value);
extern int32_t unit_get_param_value(uint8_t id);
extern const char *unit_get_param_str_value(uint8_t id, int32_t value);

#ifdef TS_WRAP_MK2
static unit_runtime_osc_context_t s_ctx;
#endif

static int failures;

/* The drumlogue's accepted characters for a parameter name, from
 * platform/drumlogue/README.md.  The microKORG2's list also allows `_`, but
 * a name valid on the stricter of the two shows on both, and an invalid one
 * fails silently: the drumlogue panel stops at the first character it does
 * not accept, so K_TUNE is drawn as "K".  Hence the check here -- the device
 * will not tell you. */
static int name_chars_ok(const char *s) {
    static const char ok[] =
        " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
        "!?#$%&'()*+,-.:;<=>@";

    if (!s) return 0;
    for (; *s; s++)
        if (!strchr(ok, *s)) return 0;
    return 1;
}

static void check(int ok, uint8_t id, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: param %u: %s\n", (unsigned)id, what);
        failures++;
    }
}

/* `published` is what the host asks about; `native` is what the module
 * declared, which is the value the readout must show. */
static void expect(uint8_t id, int32_t published, int32_t native) {
    const char *s = unit_get_param_str_value(id, published);
    const char *text = TS_PARAM_STR(id, native);
    char        want[TS_READOUT_LEN];

    check(s != 0, id, "returns a string");
    if (!s) return;
    if (text)
        snprintf(want, sizeof want, "%s", text);
    else
        snprintf(want, sizeof want, "%d", (int)native);
    check(strcmp(s, want) == 0, id,
          "the value alone, because the header names the knob");
}

static unit_runtime_desc_t make_desc(void) {
    unit_runtime_desc_t d;

    memset(&d, 0, sizeof d);
    d.target     = unit_header.target;
    d.api        = unit_header.api;
    d.samplerate = 48000;
#ifdef TS_WRAP_MK2
    d.frames_per_buffer = TS_MAX_FRAMES;
    d.output_channels   = 8;
    d.hooks.runtime_context = &s_ctx;
#else
    d.output_channels = 2;
#endif
    return d;
}

int main(void) {
    unit_runtime_desc_t d;
    const ts_module_t  *m;
    char                keep[TS_READOUT_LEN];
    uint8_t             i;

    check(unit_header.num_params == (uint32_t)TS_P_COUNT, 0,
          "header declares the config's parameters");

    /* The device asks for this string only when the descriptor says strings;
     * for any other type it formats the value itself and the name is gone.
     * This is what rgkphost's header.c does as well. */
    for (i = 0; i < TS_P_COUNT; i++)
        check(unit_header.params[i].type == (uint8_t)TS_PTYPE_STRINGS, i,
              "declared as strings, so the device asks for the readout");

    /* A panel draws the readouts as it collects them, which can be before
     * unit_init has run.  The answer must already be the module's own value --
     * on microKORG2 the published 0..1000 knob position is NOT it. */
    m = ts_module();
    check(m != 0 && m->num_params == TS_P_COUNT, 0, "module table matches");
    for (i = 0; i < TS_P_COUNT; i++) {
        /* The knob's name is not hand-written anywhere: ts_config.h expands
         * the module's one TS_MODULE_PARAMS list into both tables, so a
         * parameter cannot be called one thing on the header and another in
         * the DSP.  The readout below depends on this, since it no longer
         * repeats the name. */
        check(strcmp(unit_header.params[i].name, m->params[i].name) == 0, i,
              "the header row carries the module's own parameter name");
        check(name_chars_ok(unit_header.params[i].name), i,
              "the name uses only characters the drumlogue accepts "
              "(no underscore: it is drawn as the part before it)");
        expect(i, unit_header.params[i].init, m->params[i].init);
    }

    d = make_desc();
    if (unit_init(&d) != 0) {
        fprintf(stderr, "FAIL: unit_init\n");
        return 1;
    }

    /* Every declared value, at both ends of its range. */
    for (i = 0; i < TS_P_COUNT; i++) {
        expect(i, unit_header.params[i].init, m->params[i].init);
        expect(i, unit_header.params[i].max, m->params[i].max);
    }

    /* The panel's own sequence: set, read back, ask about what it read. */
    for (i = 0; i < TS_P_COUNT; i++) {
        unit_set_param_value(i, unit_header.params[i].max);
        expect(i, unit_get_param_value(i), m->params[i].max);
    }

    /* A panel collects every string before drawing any, so one id's answer
     * must not overwrite another's. */
    {
        const char *a = unit_get_param_str_value(0,
                                                 unit_header.params[0].init);
        check(a != 0, 0, "first readout exists");
        if (a) {
            snprintf(keep, sizeof keep, "%s", a);
            if (TS_P_COUNT > 1)
                (void)unit_get_param_str_value(1, unit_header.params[1].init);
            check(strcmp(a, keep) == 0, 0,
                  "readouts do not overwrite each other");
        }
    }

    check(unit_get_param_str_value((uint8_t)TS_P_COUNT, 0) == 0,
          (uint8_t)TS_P_COUNT, "an id past the table has no string");

    /* The range is the parameter's own: no 0..127 assumption and no screen
     * width assumption.  A module free to declare more resolution gets it. */
    {
        char buf[TS_READOUT_LEN];

        check(strcmp(ts_readout(buf, sizeof buf, "CUTOFF", 4095, 0),
                     "CUTOFF 4095") == 0, 0, "a value above 127");
        check(strcmp(ts_readout(buf, sizeof buf, "PAN", -1234, 0),
                     "PAN -1234") == 0, 0, "a negative value");
        check(strcmp(ts_readout(buf, sizeof buf, "WAVE", 2, "Square"),
                     "WAVE Square") == 0, 0, "the module's own words");
    }

    snprintf(keep, sizeof keep, "%s",
             unit_get_param_str_value(0, unit_header.params[0].init));
    unit_teardown();

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: %s %s read-outs, %u parameters, e.g. \"%s\"\n",
#ifdef TS_WRAP_MK2
           "microKORG2",
#else
           "drumlogue",
#endif
           unit_header.name, (unsigned)TS_P_COUNT, keep);
    return 0;
}
