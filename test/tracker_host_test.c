/*
 * test/tracker_host_test.c - the Tracker host against a real .synthmodule.
 *
 * Runs under qemu-arm (the module is ARM code): scans a directory through the
 * POSIX platform, loads each module, prints the metadata it read out of the
 * relocated image, then triggers a few notes and renders 128-frame blocks.  A
 * module that loads but produces silence is a failure, so the check covers
 * the vtable, the relocations and the audio path together.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform_posix.h"
#include "ts_tracker_host.h"

static unsigned long amplitude(const ts_q15_t *buf, uint32_t frames) {
    unsigned long peak = 0;
    uint32_t i;

    for (i = 0; i < frames; i++) {
        long v = buf[i] < 0 ? -(long)buf[i] : (long)buf[i];
        if ((unsigned long)v > peak) peak = (unsigned long)v;
    }
    return peak;
}

int main(int argc, char **argv) {
    static const unsigned notes[] = { 36u, 38u, 60u, 48u, 72u };
    const char *dir = argc > 1 ? argv[1] : ".";
    const ts_module_t *m;
    void *inst;
    ts_q15_t buf[TS_TRACKER_FRAMES];
    int n, i;
    int sounded = 0;

    n = ts_tracker_host_scan(&ts_tracker_platform_posix, dir);
    if (n < 0) {
        fprintf(stderr, "scan: %s\n", ts_tracker_host_error());
        return 1;
    }
    printf("scan: %d module(s) in %s\n", n, dir);
    for (i = 0; i < n; i++) {
        const ts_tracker_entry_t *e = ts_tracker_host_entry(i);

        printf("  [%d] %-30s %-16s %u params %u voices\n", i, e->path,
               e->name ? e->name : "?", e->params, e->voices);
    }
    if (n == 0) {
        fprintf(stderr, "nothing loadable: %s\n", ts_tracker_host_error());
        return 1;
    }

    if (!ts_tracker_host_select(0)) {
        fprintf(stderr, "select: %s\n", ts_tracker_host_error());
        return 1;
    }
    m = ts_tracker_host_module();
    if (!m) {
        fprintf(stderr, "module: %s\n", ts_tracker_host_error());
        return 1;
    }
    printf("selected: %s (abi %08x, struct %u, instance %u B)\n",
           m->name ? m->name : "?", (unsigned)m->abi_version,
           (unsigned)m->struct_size, (unsigned)m->instance_size);
    for (i = 0; i < (int)m->num_params && i < (int)TS_MAX_PARAMS; i++) {
        const ts_param_t *p = &m->params[i];

        printf("  param %d: %-12s %5d..%-5d init %-5d type %u\n", i,
               p->name ? p->name : "?", p->min, p->max, p->init,
               (unsigned)p->type);
    }

    inst = ts_tracker_host_instance_new();
    if (!inst) {
        fprintf(stderr, "instance: %s\n", ts_tracker_host_error());
        return 1;
    }

    for (i = 0; i < (int)(sizeof notes / sizeof notes[0]); i++) {
        unsigned long peak = 0;
        int b;

        if (m->all_notes_off) m->all_notes_off(inst);
        m->note_on(inst, (uint8_t)notes[i], 100);
        for (b = 0; b < 8; b++) {
            unsigned long p;

            memset(buf, 0, sizeof buf);
            m->render(inst, buf, TS_TRACKER_FRAMES);
            p = amplitude(buf, TS_TRACKER_FRAMES);
            if (p > peak) peak = p;
        }
        printf("  note %-3u peak %5lu%s\n", notes[i], peak,
               peak ? "" : " (silent)");
        if (peak) sounded = 1;
    }

    ts_tracker_host_instance_free(inst);
    ts_tracker_host_deselect();

    if (!sounded) {
        fprintf(stderr, "the module produced no audio\n");
        return 1;
    }
    printf("tracker host: PASS\n");
    return 0;
}
