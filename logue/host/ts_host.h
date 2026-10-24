/*
 * ts_host.h - what a logue host unit keeps between the UNIT knob and audio.
 *
 * The unit scans the device's userfs Programs directory once, at init, and
 * reads each .synthmodule's own
 * name and parameter table out of the file.  Selecting a file loads it into
 * the memory the unit already owns; the eight slots below are mapped onto that
 * module's parameters and pushed to it on the render thread.
 *
 * Nothing here is platform-specific: the drumlogue and microKORG2 unit.c files
 * differ only in where the slots sit in the header and how they render.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_HOST_H
#define TS_HOST_H

#include <stdint.h>

#include "tinysynth.h"

/* Only reached when neither set_dir nor TINYSYNTH_DIR named anything: both
 * unit.c files name their platform's userfs path at init. */
#define TS_HOST_DIR_DEFAULT "/Programs"
#define TS_HOST_MAX_FILES   32
#define TS_HOST_PATH_LEN    128
#define TS_HOST_NAME_LEN    16
#define TS_HOST_SLOTS       ((int)TS_MAX_PARAMS)
/* A copy of the module's descriptor, because the strings it points at live in
 * a mapping that is unmapped when the next module loads. */
typedef struct {
    char    name[TS_HOST_NAME_LEN];
    int16_t min;
    int16_t max;
    int16_t center;
    int16_t init;
    uint8_t type;
} ts_host_param_t;

typedef struct {
    char            path[TS_HOST_PATH_LEN];
    char            name[TS_HOST_NAME_LEN];
    uint8_t         num_params;
    ts_host_param_t params[TS_MAX_PARAMS];
} ts_host_entry_t;

/* The directory scanned.  Each unit names its platform's userfs Programs
 * directory at init (the drumlogue's is /var/lib/drumlogued/userfs/Programs,
 * the microKORG2's /var/lib/microkorgd/userfs/Programs -- regine's regroove
 * paths, verified on hardware).  TINYSYNTH_DIR overrides it, so the same unit
 * can be driven from a desktop build of dlhost/mkhost or from the test. */
void ts_host_set_dir(const char *dir);
const char *ts_host_dir(void);

/* Scan once; returns the number of loadable modules.  A file that is not a
 * module is left out of the list rather than offered and then refused. */
int ts_host_scan(void);
int ts_host_count(void);
const ts_host_entry_t *ts_host_entry(int index);

/* Which module the UNIT knob is on, or -1. */
int ts_host_selected(void);

/* Load entry `index` and reset the instance to its declared defaults.  The
 * slot positions are seeded from the file's own descriptor.  Returns 0 when
 * the file cannot be loaded. */
int ts_host_select(int index);

/* The UNIT knob's own value: clamped to the files found, -1 when there are
 * none.  Selecting starts a replay window (see ts_host_slot_set). */
void ts_host_unit_set(int32_t value);

void ts_host_deselect(void);

/* The loaded module and its instance, for the platform's render path. */
const ts_module_t *ts_host_module(void);
void *ts_host_instance(void);
int ts_host_ready(void);

/* 1 when the loaded file is a portable (wasm) module, and how many calls into
 * it WAMR has trapped on.  A unit being debugged on the instrument logs both;
 * nothing else reads them. */
int ts_host_is_wasm(void);
unsigned ts_host_failures(void);

/* What the last loaded module cost per 64-frame block with its code and data
 * warm, in microseconds.  Diagnostic only. */
uint32_t ts_host_warm_us(void);

/* Why the last file was refused ("" when none was).  Diagnostic only. */
const char *ts_host_error(void);

/* Platform constants: the knob's declared maximum (1000 on the drumlogue,
 * 1023 on the microKORG2) and whether the module's envelope is bypassed
 * (microKORG2 owns the envelope, the drumlogue does not). */
void ts_host_set_slot_max(int32_t max);
void ts_host_set_env_bypass(int bypass);
void ts_host_set_samplerate(uint32_t samplerate);

/* The declared position of a slot nobody has touched.  A part's replay lands
 * between the UNIT push and the first block; within that window this value is
 * read as "the part has nothing stored here" and the module's own default
 * stands, which is what stops a fresh part from zeroing every knob. */
#define TS_HOST_SLOT_DECL_INIT 0

/* Record a knob position.  Ignored inside the replay window when it equals the
 * declared init; otherwise the value is applied to the module on the render
 * thread, never from the callback that delivered it.
 *
 * Every delivered position counts as a turn: the device has already scaled
 * the encoder, so one position moves the value by one, as one detent does for
 * a compiled parameter, and a burst of travel moves it by one step for each
 * eight positions.  Mapping the position proportionally put a quarter of the
 * dial on each value of Tiny's 0..3 WAVE, and counting in
 * sixteenths (rgntsynth's kStepQuantum) assumed a detent of 64 -- on the
 * instrument a detent moves the number by one or two, so both needed dozens of
 * turns before the value changed.  A position repeated unchanged is a panel
 * redraw, not a turn.  For these `pos` is the encoder's position, not the
 * value's -- see ts_host_slot_get. */
void ts_host_slot_set(int slot, int32_t pos);

/* The position the slot's value sits at -- the knob position the module was
 * last given.  On a counted parameter this is where the value is, which is not
 * necessarily where the encoder is; the panel must read the value out at this
 * position, not at the one it passed in. */
int32_t ts_host_slot_get(int slot);

/* Put every slot where the loaded file's defaults say.  Called after a select
 * and at unit_init, so the runtime can read the values back and a part can
 * store them. */
void ts_host_slots_seed(void);

/* Apply the parameters the knobs have changed, at the top of a render. */
void ts_host_flush(void);

/* Close the replay window; the first block has been rendered. */
void ts_host_end_replay(void);

/* Knob position -> the module's native value, clamped to its range. */
int32_t ts_host_pos_to_value(int slot, int32_t pos);

/* The panel's string for a slot: the value's word from the module when it has
 * one ("Saw"), the module's name in at most three characters beside it when
 * both fit the device's eight-character column ("WAV Sqr"), the word alone
 * when only the long form does ("Square"), otherwise "NAME value"; "---" for a
 * slot the loaded module has no parameter in.  `pos` is the position the value
 * sits at, i.e. ts_host_slot_get(), not the value the panel passed in. */
const char *ts_host_slot_readout(int slot, int32_t pos, char *buf, uint32_t len);

/* The loaded module's own name, for the UNIT slot's readout. */
const char *ts_host_unit_readout(int32_t value);

#endif /* TS_HOST_H */
