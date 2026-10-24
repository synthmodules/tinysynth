/*
 * tshost_layout.h - where this unit's knobs sit in the microKORG2's 13.
 *
 * Page 1 is the UNIT knob and two blanks; the hosted module's parameters start
 * on page 2 (five to a page), the way rgntsynth_drumlogue's slots start there.
 * header.c and unit.c both read this file, so the knob order can only be
 * declared once.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TSHOST_LAYOUT_H
#define TSHOST_LAYOUT_H

#define TH_UNIT_NAME  "TSHost"
#define TH_NUM_PARAMS 13u

/* Where the microKORG2's own Programs live: its userfs, the path regine's
 * microKORG2 hosts scan on hardware.  The USB drive's /Programs is this
 * directory once the instrument has mounted it. */
#define TH_PROGRAMS_DIR "/var/lib/microkorgd/userfs/Programs"

#define TH_UNIT_PARAM 0
/* The files found are known only at init, so the knob is declared over the
 * most this unit will ever offer and the selection is clamped. */
#define TH_UNIT_MAX   31

#define TH_SLOT_FIRST 3
#define TH_SLOTS      8

/* The microKORG2's knob scale. */
#define TH_SLOT_MAX   1023
#define TH_SLOT_INIT  0

#endif /* TSHOST_LAYOUT_H */
