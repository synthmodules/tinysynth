/*
 * wasm_test.c - drive the host engine's portable-module path.
 *
 * The drumlogue unit can host two kinds of file: a native .synthmodule, which
 * ts_elf.c maps, and a portable build -- wasm contents in a .synthmodule
 * file, named <name>-wasm.synthmodule -- which ts_wasm_module.c gives a WAMR
 * instance.  Everything above the loader -- the scan, the UNIT list, the eight
 * slots and their replay window, the render call -- is the same code, and this
 * is what drives that code over a directory of portable files: the scan lists
 * them by the name each module gives itself, the slot table is the module's
 * own, the defaults are seeded, a knob reaches the module's get_param(), and a
 * note is audible.
 *
 * It links ts_host.c and ts_wasm_module.c with a libvmlib built for whatever
 * the harness runs on (host x86-64 here, armhf under qemu in run.sh), so the
 * same test covers the interpreter build and the adapter in one run.
 *
 *   TINYSYNTH_DIR=<dir> ./wasm_test
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tinysynth.h"
#include "ts_host.h"
#include "ts_readout.h"
#include "ts_wasm_module.h"

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static int audible(const ts_q15_t *buf, uint32_t frames) {
    uint32_t i;

    for (i = 0; i < frames; i++)
        if (buf[i] > 16 || buf[i] < -16) return 1;
    return 0;
}

/* All eight slots the host has, in the panel's terms.  A module with fewer
 * parameters leaves the rest inert, which the host reports as "---". */
static int slot_inert(int slot) {
    char buf[TS_READOUT_LEN];
    const char *r = ts_host_slot_readout(slot, ts_host_slot_get(slot),
                                         buf, sizeof buf);

    return r != NULL && strcmp(r, "---") == 0;
}

int main(void) {
    const char *dir = getenv("TINYSYNTH_DIR");
    const ts_module_t *m;
    void *inst;
    ts_q15_t buf[TS_MAX_FRAMES];
    int i, tiny = -1, count;

    if (!dir || dir[0] == '\0') {
        fprintf(stderr, "wasm_test: set TINYSYNTH_DIR to a directory of "
                        "portable .synthmodule modules\n");
        return 2;
    }

    ts_host_set_slot_max(1000);
    ts_host_set_env_bypass(0);
    ts_host_set_samplerate(48000);
    ts_host_set_dir(dir);

    count = ts_host_scan();
    check(count > 0, "the scan found at least one portable module");

    for (i = 0; i < count; i++) {
        const ts_host_entry_t *e = ts_host_entry(i);
        ts_wasm_unit_t *u;
        const ts_module_t *dm;
        uint8_t p;

        check(e != NULL, "the entry exists");
        if (!e) continue;

        printf("UNIT %d: %s (%u params) %s\n", i, e->name,
               (unsigned)e->num_params, e->path);

        /* The scan keeps what the module itself declares.  Re-open it and
         * compare, so a guess or a half-filled entry cannot pass. */
        u = ts_wasm_unit_open(e->path);
        check(u != NULL, "the entry's file opens again");
        if (!u) continue;
        dm = ts_wasm_unit_module(u);
        check(dm != NULL, "the opened unit has a descriptor");
        if (dm) {
            check(strcmp(e->name, dm->name) == 0,
                  "the entry's name is the module's name");
            check(e->num_params == dm->num_params,
                  "the entry's parameter count is the module's");
            for (p = 0; p < dm->num_params && p < TS_MAX_PARAMS; p++) {
                check(strcmp(e->params[p].name, dm->params[p].name) == 0,
                      "the slot's name is the module's");
                check(e->params[p].min == dm->params[p].min &&
                          e->params[p].max == dm->params[p].max &&
                          e->params[p].center == dm->params[p].center &&
                          e->params[p].init == dm->params[p].init,
                      "the slot's range and default are the module's");
            }
        }
        ts_wasm_unit_close(u);

        if (strcmp(e->name, "Tiny") == 0) tiny = i;
    }

    check(tiny >= 0, "the Tiny module is in the list");
    if (tiny < 0) return 1;

    check(ts_host_select(tiny), "Tiny loads through the host engine");
    check(ts_host_ready(), "the host is ready after a select");
    check(ts_host_selected() == tiny, "the selected index is Tiny");

    m = ts_host_module();
    inst = ts_host_instance();
    check(m != NULL && inst != NULL, "the module and instance are present");
    if (!m || !inst) return 1;

    /* The host seeded every slot from the file's descriptor before anything
     * rendered: that is what the panel reads at init and what a part stores. */
    for (i = 0; i < (int)ts_host_entry(tiny)->num_params && i < TS_HOST_SLOTS;
         i++) {
        char buf[TS_READOUT_LEN];
        const char *r = ts_host_slot_readout(i, ts_host_slot_get(i),
                                             buf, sizeof buf);

        check(r != NULL && r[0] != '\0' && strcmp(r, "---") != 0,
              "a declared slot has a readout");
        check(r == NULL || strlen(r) <= 8u,
              "the readout fits the device's column");
        printf("P %d: %s\n", i + 1, r ? r : "(null)");
        check(m->get_param(inst, (uint8_t)i) ==
                  ts_host_entry(tiny)->params[i].init,
              "the module holds the file's declared default");
    }
    if ((int)ts_host_entry(tiny)->num_params < TS_HOST_SLOTS)
        check(slot_inert((int)ts_host_entry(tiny)->num_params),
              "a slot past the module's parameters is inert");

    /* Defaults, a note, and the module's own render: the wasm interpreter is
     * running the DSP, and its output reaches us as Q15. */
    m->note_on(inst, 60, 127);
    memset(buf, 0, sizeof buf);
    ts_host_flush();
    m->render(inst, buf, TS_MAX_FRAMES);
    check(audible(buf, TS_MAX_FRAMES),
          "a note on the wasm module is audible at its defaults");

    /* After the first block the replay window is closed, so a position is a
     * knob: the top of the travel is the parameter's own maximum. */
    ts_host_end_replay();
    ts_host_slot_set(0, 1000);
    ts_host_flush();
    m->render(inst, buf, TS_MAX_FRAMES);
    check(m->get_param(inst, 0) == ts_host_entry(tiny)->params[0].max,
          "a knob at the top reaches the wasm module's maximum");
    check(ts_host_slot_get(0) == 1000,
          "the slot holds the position the module was given");

    ts_host_slot_set(0, 0);
    ts_host_flush();
    m->render(inst, buf, TS_MAX_FRAMES);
    check(m->get_param(inst, 0) == ts_host_entry(tiny)->params[0].min,
          "a knob at the bottom reaches the wasm module's minimum");

    /* Panic and reload: deselect tears the interpreter instance down, and the
     * next select builds a fresh one, not a reused one. */
    ts_host_slot_set(0, 1000);
    ts_host_flush();
    m->render(inst, buf, TS_MAX_FRAMES);
    check(ts_host_select(tiny), "naming the same file again is a redraw");
    ts_host_deselect();
    check(ts_host_select(tiny), "Tiny loads again after a deselect");
    check(ts_host_module() != NULL && ts_host_instance() != NULL,
          "the reloaded module is present");
    check(ts_host_module()->get_param(ts_host_instance(), 0) ==
              ts_host_entry(tiny)->params[0].init,
          "the reloaded module is back at its defaults");

    ts_host_deselect();
    check(ts_host_module() == NULL && ts_host_instance() == NULL,
          "deselect releases the wasm instance");
    check(!ts_host_ready(), "the host is not ready after a deselect");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("PASS: the host engine loads and drives portable modules\n");
    return 0;
}
