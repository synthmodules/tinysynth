/*
 * tshost_layout.h - where this unit's knobs sit in the drumlogue's 24.
 *
 * Page 1 is the UNIT knob and three blanks; the hosted module's parameters
 * start on page 2, four to a page, the way rgntsynth_drumlogue puts its OSC
 * slots there.  header.c and unit.c both read this file, so the knob order can
 * only be declared once.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TSHOST_LAYOUT_H
#define TSHOST_LAYOUT_H

#define TH_UNIT_NAME  "TSHost"
#define TH_NUM_PARAMS 24u

/* Where the drumlogue's own Programs live.  The instrument's userfs is
 * /var/lib/drumlogued/userfs, and a unit runs in the daemon's namespace, so
 * that is the path a unit opens -- the same one regine's rgnthost scans on
 * hardware.  Files are copied there as the device's Programs directory. */
#define TH_PROGRAMS_DIR "/var/lib/drumlogued/userfs/Programs"

#define TH_UNIT_PARAM 0
/* The files found are known only at init, so the knob is declared over the
 * most this unit will ever offer and the selection is clamped. */
#define TH_UNIT_MAX   31

#define TH_SLOT_FIRST 4
#define TH_SLOTS      9

/* The knob's own scale; a slot is mapped proportionally onto the module's
 * declared range, whatever that is. */
#define TH_SLOT_MAX   1000
#define TH_SLOT_INIT  0

#endif /* TSHOST_LAYOUT_H */
