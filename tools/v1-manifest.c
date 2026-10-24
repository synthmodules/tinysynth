/*
 * v1-manifest.c - write a v1 package's manifest.json from a module's config.h.
 *
 * A logue SDK v1 oscillator's manifest is the one thing its build cannot
 * derive: the parameter table a device reads is a JSON file, not a C table the
 * compiler was already given.  Written by hand it would be a second copy of
 * the module's ranges, and the copy would be the one that is wrong -- the same
 * mistake the compiled wrappers avoid by expanding TS_MODULE_PARAMS into their
 * header.
 *
 * So this is the module's config.h, expanded into the manifest instead.  The
 * count is capped at the six a v1 oscillator is given (ts_v1.h), which is why
 * the manifest and wrap/v1/unit.c agree on what the sixth knob is without
 * either being able to drift.
 *
 *   cc -Iinclude -Imodules/<module> -Iwrap/v1 -o v1-manifest tools/v1-manifest.c
 *   ./v1-manifest [dev_id [prg_id]] > manifest.json
 *
 * logue/build-v1.sh runs exactly this before it packages the three devices.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdio.h>
#include <stdlib.h>

#include "tinysynth.h"
#include "config.h"
#include "ts_config.h"
#include "ts_v1.h"

static int n;

#define TS_V1_ROW_ONE(name, min, max, center, init, type)                    \
    do {                                                                     \
        if (n < (int)TS_V1_PARAM_COUNT) {                                    \
            printf("%s\n            [\"%s\", %d, %d, \"\"]",                 \
                   n != 0 ? "," : "", #name, (int)(min), (int)(max));        \
            n++;                                                             \
        }                                                                    \
    } while (0);

int main(int argc, char **argv) {
    int dev_id = TS_V1_DEV_ID;
    int prg_id = TS_V1_PRG_ID;

    /* A second module from the same developer needs its own prg_id, or a
     * device sees two programs in one slot. */
    if (argc > 1) dev_id = atoi(argv[1]);
    if (argc > 2) prg_id = atoi(argv[2]);

    printf("{\n");
    printf("    \"header\" :\n");
    printf("    {\n");
    /* The build rewrites this to the device being packaged; the SDK's own name
     * for the shared v1 platform is nutekt-digital. */
    printf("        \"platform\" : \"nutekt-digital\",\n");
    printf("        \"module\" : \"osc\",\n");
    printf("        \"api\" : \"1.1-0\",\n");
    printf("        \"dev_id\" : %d,\n", dev_id);
    printf("        \"prg_id\" : %d,\n", prg_id);
    printf("        \"version\" : \"1.0-0\",\n");
    printf("        \"name\" : \"%s\",\n", TS_MODULE_NAME);
    printf("        \"num_param\" : %d,\n", (int)TS_V1_PARAM_COUNT);
    printf("        \"params\" : [");
    TS_MODULE_PARAMS(TS_V1_ROW_ONE)
    printf("\n        ]\n");
    printf("    }\n");
    printf("}\n");
    return 0;
}
