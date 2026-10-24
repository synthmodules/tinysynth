/*
 * ts_v1.h - what the logue SDK v1 wrapper and its generated manifest share.
 *
 * The three v1 devices (NTS-1 mkI, prologue, minilogue xd) give a user
 * oscillator six edit parameters.  A module that declares more keeps its
 * declared defaults for the rest, because there is no seventh knob to reach
 * them with -- see wrap/v1/unit.c.
 *
 * The package's manifest declares that count and the wrapper's _hook_param
 * enforces it, so the number lives here and both read it: the manifest is
 * generated from the module's config.h by tools/v1-manifest.c, and a count
 * written twice is a count that drifts.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_V1_H
#define TS_V1_H

#include "ts_config.h"   /* TS_PARAM_COUNT */

#define TS_V1_MAX_PARAMS 6

enum {
    TS_V1_PARAM_COUNT = (TS_PARAM_COUNT < TS_V1_MAX_PARAMS)
                        ? TS_PARAM_COUNT
                        : TS_V1_MAX_PARAMS
};

/* The program's identity in the manifest.  dev_id is the developer's, and the
 * other v1 units here share it (RD1, Birds, Frogs, Hakkuh, Morsen) so a device
 * keeps them together; prg_id is this unit's slot inside it, and those five
 * have 1..5.  A second module built for the same dev_id needs its own prg_id:
 * tools/v1-manifest.c takes both as arguments ([dev_id [prg_id]]), and
 * logue/build-v1.sh passes DEV_ID and PRG_ID through to it. */
#define TS_V1_DEV_ID 1920103542
#define TS_V1_PRG_ID 6

#endif /* TS_V1_H */
