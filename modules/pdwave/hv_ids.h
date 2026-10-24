/*
 * modules/pdwave/hv_ids.h - what the generic hvcc shim needs to know about
 * this patch.
 *
 * This file is the seam between the generator and the framework: regenerate
 * hv/ from patch.pd, then check that the receiver names below still match the
 * ones in hv/Heavy_Pdwave.h (for @hv_param knobs) and hv/Heavy_Pdwave.cpp
 * (for plain receivers).  The Makefile treats a module with hv_ids.h as an
 * hvcc module and builds it with wrap/hvcc/ts_hv_module.c.
 *
 * The order of TS_HV_PARAM_RXS is the order of TS_MODULE_PARAMS in config.h.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_MODULE_HV_IDS_H
#define TS_MODULE_HV_IDS_H

#include "Heavy_Pdwave.h"

#define TS_HV_NEW hv_Pdwave_new_with_options

/* Receivers the shim drives.  ts_freq is the note pitch in Hz and is not a
 * knob: it feeds the patch's oscillator directly.  A receiver that is not an
 * @hv_param has no constant in Heavy_Pdwave.h, so its hash is written out
 * here (the generator prints it from the dispatch switch).  tune is the first
 * knob. */
#define TS_HV_RX_TS_FREQ 0xC27B4F58u

#define TS_HV_PARAM_RXS \
    HV_PDWAVE_PARAM_IN_TUNE, \
    HV_PDWAVE_PARAM_IN_CUTOFF, \
    HV_PDWAVE_PARAM_IN_LEVEL

/* Heavy's message pool and input queue, in kilobytes.  The pool holds
 * scheduled messages; 2 KB is roomy for a patch with three knobs. */
#define TS_HV_POOL_KB 2
#define TS_HV_INQ_KB  2

/* Static arena per voice in bytes.  hv_getSize() on this patch reports about
 * 4.3 KB with the settings above; 8 KB leaves room for a larger patch while
 * keeping the module's .bss modest.  Bump it together with TS_HV_POOL_KB. */
#define TS_HV_POOL_BYTES 8192

#endif /* TS_MODULE_HV_IDS_H */
