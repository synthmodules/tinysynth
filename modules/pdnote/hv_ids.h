/*
 * modules/pdnote/hv_ids.h - a patch that uses notein instead of ts_freq.
 *
 * hvcc turns Pd's notein into its internal __hv_notein receiver.  The name is
 * fixed, so its hash is 0x67E37CA3 in every generated patch; the shim sends a
 * three-element [pitch, velocity, channel] message there on note-on and a
 * velocity-0 message on note-off.  The generator prints this hash too.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_HV_IDS_H
#define TS_MODULE_HV_IDS_H

#include "Heavy_Pdnote.h"

#define TS_HV_NEW hv_Pdnote_new_with_options

/* __hv_notein: notein turns the ABI's note calls into a Pd note stream. */
#define TS_HV_RX_TS_NOTEIN 0x67E37CA3u

#define TS_HV_PARAM_RXS \
    HV_PDNOTE_PARAM_IN_CUTOFF, \
    HV_PDNOTE_PARAM_IN_LEVEL

#define TS_HV_POOL_KB 2
#define TS_HV_INQ_KB  2

#define TS_HV_POOL_BYTES 8192

#endif /* TS_MODULE_HV_IDS_H */
