/*
 * header.c - the microKORG2's view of this unit: UNIT, blanks, nine slots.
 *
 * Every parameter is declared strings, for the same reason as the drumlogue
 * unit: the module's names come from the file at runtime, and a numeric type
 * would have the panel print a value with no name in front of it.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stdint.h>

#include "microkorg2_unit.h"
#include "tshost_layout.h"

#define TH_BLANK_ROW \
    { 0, 0, 0, 0, (uint8_t)MK2_PTYPE_NONE, 0, 0, 0, {""} }

#define TH_SLOT_ROW(n) \
    { 0, TH_SLOT_MAX, 0, TH_SLOT_INIT, (uint8_t)MK2_PTYPE_STRINGS, 0, 0, 0, \
      {"P " #n} },

TS_UNIT_HEADER const unit_header_t unit_header = {
    .header_size = sizeof(unit_header_t),
    .target      = MK2_TARGET_OSC,
    .api         = MK2_API_VERSION,
    .dev_id      = 0x0000u,
    .unit_id     = 0x0001u,
    .version     = 0x00010000u,
    .name        = TH_UNIT_NAME,
    .num_presets = 0,
    .num_params  = TH_NUM_PARAMS,
    .params = {
        { 0, TH_UNIT_MAX, 0, 0, (uint8_t)MK2_PTYPE_STRINGS, 0, 0, 0, {"UNIT"} },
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
        TH_BLANK_ROW
    }
};

typedef char th_slot_fit_check[
    (TH_SLOT_FIRST + TH_SLOTS <= (int)MK2_MAX_PARAMS) ? 1 : -1];
typedef char th_num_params_check[
    (TH_NUM_PARAMS == MK2_MAX_PARAMS) ? 1 : -1];
