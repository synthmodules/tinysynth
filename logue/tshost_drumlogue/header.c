/*
 * header.c - the drumlogue's view of this unit: UNIT, blanks, then nine slots.
 *
 * Every parameter is declared `k_unit_param_type_strings`, because that is the
 * only type for which the runtime calls unit_get_param_str_value() -- the
 * hosted module's own name and its parameters cannot be known at build time,
 * so the unit has to spell them, and a numeric type would make the panel
 * format a bare value instead.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>

#include "drumlogue_unit.h"
#include "tshost_layout.h"

#define TH_BLANK_ROW \
    { 0, 0, 0, 0, (uint8_t)DL_PTYPE_NONE, 0, 0, 0, {""} }

#define TH_SLOT_ROW(n) \
    { 0, TH_SLOT_MAX, 0, TH_SLOT_INIT, (uint8_t)DL_PTYPE_STRINGS, 0, 0, 0, \
      {"P " #n} },

TS_UNIT_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = DL_TARGET_SYNTH,
    .api         = DL_API_VERSION,
    .dev_id      = 0x0000u,
    .unit_id     = 0x0001u,
    .version     = 0x00010000u,
    .name        = TH_UNIT_NAME,
    .num_presets = 0,
    .num_params  = TH_NUM_PARAMS,
    .params = {
        { 0, TH_UNIT_MAX, 0, 0, (uint8_t)DL_PTYPE_STRINGS, 0, 0, 0, {"UNIT"} },
        TH_BLANK_ROW,
        TH_BLANK_ROW,
        TH_BLANK_ROW,
        TH_SLOT_ROW(1)
        TH_SLOT_ROW(2)
        TH_SLOT_ROW(3)
        TH_SLOT_ROW(4)
        TH_SLOT_ROW(5)
        TH_SLOT_ROW(6)
        TH_SLOT_ROW(7)
        TH_SLOT_ROW(8)
        TH_SLOT_ROW(9)
        /* The rest of the 24 stay zero: blank knobs on page 4. */
    }
};

/* The layout is the ABI; a change to either constant breaks every part saved
 * against this unit, so it is worth failing the build over. */
typedef char th_slot_fit_check[
    (TH_SLOT_FIRST + TH_SLOTS <= (int)DL_MAX_PARAMS) ? 1 : -1];
typedef char th_num_params_check[
    (TH_NUM_PARAMS == DL_MAX_PARAMS) ? 1 : -1];
