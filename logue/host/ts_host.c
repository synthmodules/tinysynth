/*
 * ts_host.c - the loaded module, the knob positions, and the file scan.
 *
 * The unit is a *host*: it owns one tinysynth instance and points it at a file
 * the player chooses.  The parameter names and ranges come from the module's
 * own descriptor, copied out of the file when /Programs was scanned; the words
 * a value is spelled with ("Saw", "Sqr") can only come from the module itself
 * and are asked for as the panel draws, because a host's header was written
 * before the module was chosen.  Neither depends on the audio thread having
 * got round to a parameter change.
 *
 * The three rules this file exists to keep:
 *
 *   - scan once, because the runtime caches the `const char*` it is handed;
 *   - seed a slot from the file's declared default, because a hosted synth
 *     should come up sounding like its author set it up, not like eight knobs
 *     at the bottom of their travel;
 *   - mark a parameter change dirty and apply it at the top of a render, so
 *     the mapping never races the audio callback.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "ts_host.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ts_elf.h"
#include "ts_readout.h"
#if defined(TS_HOST_WASM)
#include "ts_wasm_module.h"
#endif

#define TS_HOST_SUFFIX ".synthmodule"

/* The unit's statics, not the heap: a module instance is bounded by the ABI,
 * and the scan table is read once at init and never grows. */
static ts_host_entry_t s_entries[TS_HOST_MAX_FILES];
static int             s_count;
static int             s_scanned;

static char            s_dir[TS_HOST_PATH_LEN];
static char            s_platform_dir[TS_HOST_PATH_LEN];

/* Why the last file was refused.  Nothing on the panel shows it -- a player
 * cannot act on it -- but a build that is being debugged on the instrument
 * can, and "no modules" without a reason is half an answer. */
static char            s_error[128];

static ts_elf_t       *s_img;
#if defined(TS_HOST_WASM)
static ts_wasm_unit_t *s_wasm;
#endif
static const ts_module_t *s_mod;
static void           *s_inst;
static uint8_t         s_inst_mem[TS_MAX_INSTANCE_BYTES];
static int             s_selected = -1;

/* Which file the UNIT knob is on.  Changing it opens a file and tears the old
 * module down, and the render callback may be inside that module at the moment
 * the knob is delivered, so a load is not done in the callback that asked for
 * it and not done on the render thread either (see ts_host_unit_set). */
static int             s_unit = -1;

static int32_t         s_slot_max = 1000;
static int             s_env_bypass;
static uint32_t        s_samplerate;

/* Slot positions, and the native values waiting to go to the module. */
static int32_t         s_pos[TS_HOST_SLOTS];
/* The encoder position the device last delivered for the slot.  On a replayed
 * part it is the same as s_pos; on a turn it is the device's own number, which
 * is what the next turn is counted from -- s_pos moves to the place the value
 * now stands, and the two are deliberately not the same number. */
static int32_t         s_last_pos[TS_HOST_SLOTS];
static int32_t         s_pending[TS_HOST_SLOTS];
static uint32_t        s_dirty;
static int             s_replay;

/* A counted slot moves one value for every position the device delivers, and
 * one more for each TS_HOST_TURN_UNIT of travel in a single delivery.
 *
 * The device has already done the scaling: it moves a parameter's own value,
 * and what reaches this unit is that value on the 0..1000 range this slot
 * declares.  Mapping it back proportionally onto a 0..3 parameter put a
 * quarter of the dial on each value, and counting in sixteenths (rgntsynth's
 * kStepQuantum) assumed one detent moved the number by 64.  On this instrument
 * a detent moves it by one or two, so both rules left WAVE needing dozens of
 * turns before anything happened.  Count the positions instead: a detent is a
 * step, as it is for a compiled parameter, and a burst is as many steps as it
 * has travel. */
#define TS_HOST_TURN_UNIT 8

/* ---------------------------------------------------------------- helpers -- */

static void copy_text(char *dst, size_t size, const char *src) {
    size_t n;

    if (size == 0u) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= size) n = size - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void set_error(const char *what, const char *detail) {
    size_t n = (size_t)snprintf(s_error, sizeof s_error, "%s", what ? what : "");

    if (detail && detail[0] != '\0' && n < sizeof s_error)
        snprintf(s_error + n, sizeof s_error - n, ": %s", detail);
}

const char *ts_host_error(void) {
    return s_error;
}

/* <dir>/<name>, truncated rather than overflowing.  Written out by hand
 * because snprintf cannot be told the bound it needs here, and a directory
 * entry's name is not this unit's to limit. */
static void path_join(char *dst, size_t size, const char *dir, const char *name) {
    size_t n, m;

    if (size == 0u) return;
    n = strlen(dir);
    m = strlen(name);
    if (n > size - 1u) n = size - 1u;
    memcpy(dst, dir, n);
    if (n + 1u >= size) {
        dst[size - 1u] = '\0';
        return;
    }
    dst[n++] = '/';
    if (m > size - 1u - n) m = size - 1u - n;
    memcpy(dst + n, name, m);
    dst[n + m] = '\0';
}

static const ts_host_entry_t *selected_entry(void) {
    if (s_selected < 0 || s_selected >= s_count) return NULL;
    return &s_entries[s_selected];
}

/* A module is only usable if it promised the ABI this unit was compiled
 * against and supplied every callback the render path calls.  Checking here
 * means the render path never has to.
 *
 * The size check is the vtable as it stood before param_str was appended, not
 * today's: a module built against an older header is still a module, and it
 * simply has no words for its values.  Requiring the whole struct would make
 * a newly built unit refuse every .synthmodule already on the instrument. */
static int module_ok(const ts_module_t *m) {
    return m != NULL &&
           TS_ABI_OK(m->abi_version) &&
           m->struct_size >= TS_MODULE_BASE_BYTES &&
           m->name != NULL &&
           m->params != NULL &&
           m->num_params <= TS_MAX_PARAMS &&
           m->instance_size <= TS_MAX_INSTANCE_BYTES &&
           m->init != NULL && m->reset != NULL &&
           /* render_voice is for oscillator-slot hosts; this file host only
            * mixes with render(), and a wasm module has no stride render. */
           m->render != NULL &&
           m->set_param != NULL && m->get_param != NULL &&
           m->set_env_bypass != NULL;
}

typedef const ts_module_t *(*ts_get_module_fn)(void);

/* The module's one dynamic symbol.  A cast between an object pointer and a
 * function pointer is not something ISO C allows, so it goes through memcpy,
 * which the compiler turns into nothing on an ARM where both are 32 bits. */
static const ts_module_t *module_of(const ts_elf_t *img) {
    ts_get_module_fn get = NULL;
    void *sym;

    sym = ts_elf_sym(img, "ts_module");
    if (!sym) return NULL;
    if (sizeof(get) != sizeof(sym)) return NULL;
    memcpy(&get, &sym, sizeof get);
    if (!get) return NULL;
    return get();
}

#if defined(TS_HOST_WASM)
/* A portable module is a wasm32 file wearing the .synthmodule name, so it can
 * sit in Programs beside the native builds of other modules (and of itself,
 * as <name>-wasm.synthmodule).  The first four bytes are the wasm magic
 * "\0asm"; an ELF file's are "\177ELF".  The extension cannot tell them
 * apart, the contents can. */
static int file_is_wasm(const char *path) {
    unsigned char magic[4];
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f) return 0;
    n = fread(magic, 1, sizeof magic, f);
    fclose(f);
    return n == sizeof magic && magic[0] == 0x00 && magic[1] == 'a' &&
           magic[2] == 's' && magic[3] == 'm';
}
#endif

static int entry_filter(const struct dirent *d) {
    size_t n = strlen(d->d_name);
    size_t s = strlen(TS_HOST_SUFFIX);

    if (n <= s) return 0;
    return strcmp(d->d_name + n - s, TS_HOST_SUFFIX) == 0;
}

/* --------------------------------------------------------------- scanning -- */

/* The unit names the directory its platform keeps units in.  It is a default
 * rather than the answer: TINYSYNTH_DIR overrides it, which is how the same
 * unit is driven from a staging directory on a desktop. */
void ts_host_set_dir(const char *dir) {
    if (dir && dir[0] != '\0')
        copy_text(s_platform_dir, sizeof s_platform_dir, dir);
    s_dir[0] = '\0';
}

const char *ts_host_dir(void) {
    const char *env;

    if (s_dir[0] != '\0') return s_dir;
    env = getenv("TINYSYNTH_DIR");
    if (env && env[0] != '\0')
        snprintf(s_dir, sizeof s_dir, "%s", env);
    else if (s_platform_dir[0] != '\0')
        snprintf(s_dir, sizeof s_dir, "%s", s_platform_dir);
    else
        snprintf(s_dir, sizeof s_dir, "%s", TS_HOST_DIR_DEFAULT);
    return s_dir;
}

/* Copy the parts of a module's descriptor the scan keeps.  The strings are
 * copied because the module is unmapped (or its instance destroyed) before the
 * next entry is read. */
static void fill_entry(ts_host_entry_t *e, const ts_module_t *m) {
    uint8_t i;

    copy_text(e->name, sizeof e->name, m->name);
    e->num_params = (uint8_t)m->num_params;
    for (i = 0; i < e->num_params; i++) {
        e->params[i].min = m->params[i].min;
        e->params[i].max = m->params[i].max;
        e->params[i].center = m->params[i].center;
        e->params[i].init = m->params[i].init;
        e->params[i].type = m->params[i].type;
        copy_text(e->params[i].name, sizeof e->params[i].name,
                  m->params[i].name);
    }
}

/* Read one file's identity and parameter table.  The module is loaded to do
 * it -- the table's name pointers are only valid once the relocations have
 * been applied (or the wasm instance exists) -- and released again, so a scan
 * costs one load per file and leaves nothing behind. */
static int read_entry(ts_host_entry_t *e, const char *file) {
    const ts_module_t *m;

    memset(e, 0, sizeof *e);
    path_join(e->path, sizeof e->path, ts_host_dir(), file);

#if defined(TS_HOST_WASM)
    if (file_is_wasm(e->path)) {
        ts_wasm_unit_t *u = ts_wasm_unit_open(e->path);
        if (!u) {
            set_error("wasm open", ts_wasm_unit_error());
            return 0;
        }
        m = ts_wasm_unit_module(u);
        if (!module_ok(m)) {
            set_error("not a module (wasm)", file);
            ts_wasm_unit_close(u);
            return 0;
        }
        fill_entry(e, m);
        ts_wasm_unit_close(u);
        return 1;
    }
#endif

    {
        ts_elf_t *img = ts_elf_open(e->path);
        if (!img) {
            set_error("elf open", file);
            return 0;
        }
        m = module_of(img);
        if (!module_ok(m)) {
            set_error("not a module (elf)", file);
            ts_elf_close(img);
            return 0;
        }
        fill_entry(e, m);
        ts_elf_close(img);
        return 1;
    }
}

int ts_host_scan(void) {
    struct dirent **list = NULL;
    int found, i, count = 0;

    if (s_scanned) return s_count;
    s_scanned = 1;

    found = scandir(ts_host_dir(), &list, entry_filter, alphasort);
    if (found < 0) return 0;

    for (i = 0; i < found && count < TS_HOST_MAX_FILES; i++) {
        if (read_entry(&s_entries[count], list[i]->d_name)) count++;
    }
    for (i = 0; i < found; i++) free(list[i]);
    free(list);

    /* Published last: a reader sees either none of the new list or all of it. */
    s_count = count;
    return count;
}

int ts_host_count(void) {
    return s_count;
}

const ts_host_entry_t *ts_host_entry(int index) {
    if (index < 0 || index >= s_count) return NULL;
    return &s_entries[index];
}

/* --------------------------------------------------------------- loading -- */

/* What a loaded module costs per block once it is warm, and the warming itself.
 *
 * The first block after a load is not the steady state: the module's code and
 * data are cold, and on the instrument that block is the one the audio thread
 * has no time for -- the first render of a freshly loaded module measured
 * 534 us against a 1000 us deadline, and the instrument went quiet.  Rendering
 * a few blocks here, where a millisecond costs nothing, leaves the audio thread
 * the steady state only.  The time is kept for the diagnostic log, because a
 * device that answers "how much does a block cost" needs no second round trip.
 */
#define TS_HOST_WARM_BLOCKS 32

static uint32_t s_warm_us;

static void warm_up(const ts_module_t *m, void *inst) {
    static ts_q15_t scratch[TS_MAX_FRAMES];
    struct timespec a, b;
    uint32_t i;

    s_warm_us = 0;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (i = 0; i < TS_HOST_WARM_BLOCKS; i++) {
        memset(scratch, 0, sizeof scratch);
        m->render(inst, scratch, 64);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    {
        long us = (b.tv_sec - a.tv_sec) * 1000000L +
                  (b.tv_nsec - a.tv_nsec) / 1000L;

        s_warm_us = us > 0 ? (uint32_t)(us / TS_HOST_WARM_BLOCKS) : 0u;
    }
}

uint32_t ts_host_warm_us(void) {
    return s_warm_us;
}

static void unload(void) {
    if (s_mod && s_inst) s_mod->reset(s_inst);
    s_mod = NULL;
    s_inst = NULL;
#if defined(TS_HOST_WASM)
    if (s_wasm) ts_wasm_unit_close(s_wasm);
    s_wasm = NULL;
#endif
    if (s_img) ts_elf_close(s_img);
    s_img = NULL;
    s_selected = -1;
    s_dirty = 0;
}

static int load_index(int index) {
    const ts_host_entry_t *e;
    ts_elf_t *img = NULL;
#if defined(TS_HOST_WASM)
    ts_wasm_unit_t *wasm = NULL;
#endif
    const ts_module_t *m;
    void *inst;
    ts_desc_t d;
    uint8_t i;

    if (index < 0 || index >= s_count) return 0;
    e = &s_entries[index];

#if defined(TS_HOST_WASM)
    if (file_is_wasm(e->path)) {
        wasm = ts_wasm_unit_open(e->path);
        if (!wasm) {
            set_error("wasm open", ts_wasm_unit_error());
            return 0;
        }
        m = ts_wasm_unit_module(wasm);
        if (!module_ok(m)) {
            set_error("not a module (wasm)", e->path);
            ts_wasm_unit_close(wasm);
            return 0;
        }
        inst = ts_wasm_unit_instance(wasm);
    } else
#endif
    {
        img = ts_elf_open(e->path);
        if (!img) {
            set_error("elf open", e->path);
            return 0;
        }
        m = module_of(img);
        if (!module_ok(m)) {
            set_error("not a module (elf)", e->path);
            ts_elf_close(img);
            return 0;
        }
        memset(s_inst_mem, 0, sizeof s_inst_mem);
        inst = s_inst_mem;
    }

    d.samplerate = s_samplerate ? s_samplerate : 48000u;
    d.max_frames = (uint16_t)TS_MAX_FRAMES;
    d.input_channels = 0;
    d.output_channels = 1;
    if (m->init(inst, &d) != 0) {
        set_error("module init refused", e->path);
        if (img) ts_elf_close(img);
#if defined(TS_HOST_WASM)
        if (wasm) ts_wasm_unit_close(wasm);
#endif
        return 0;
    }
    /* Push every declared default: an unpushed parameter reads as NaN, and a
     * module whose default is not zero would come up silent. */
    for (i = 0; i < m->num_params; i++)
        m->set_param(inst, i, m->params[i].init);
    m->set_env_bypass(inst, (uint8_t)(s_env_bypass ? 1 : 0));
    warm_up(m, inst);

    s_img = img;
#if defined(TS_HOST_WASM)
    s_wasm = wasm;
#endif
    s_mod = m;
    s_inst = inst;
    s_selected = index;
    s_replay = 1;
    ts_host_slots_seed();
    return 1;
}

/* A selection is loaded here, on the thread that asked for it.  A load is tens
 * of milliseconds for a portable module and the render callback has one
 * millisecond a block for every track on the instrument, so it must not happen
 * there.  The unit is monophonic and the daemon hands it one callback at a
 * time, so nothing else is needed to keep the two apart. */
int ts_host_select(int index) {
    if (index < 0 || index >= s_count) return 0;
    if (index == s_selected && s_mod && s_inst) {
        s_unit = index;
        return 1;
    }
    unload();
    if (!load_index(index)) return 0;
    s_unit = index;
    return 1;
}

void ts_host_unit_set(int32_t value) {
    if (s_count <= 0) return;
    if (value < 0) value = 0;
    if (value >= s_count) value = s_count - 1;
    if ((int)value == s_unit && s_mod && s_inst) {
        /* The same file, named again: this is the replay's UNIT push, and the
         * window it opens is what tells a part's zeros from a knob. */
        s_replay = 1;
        return;
    }
    (void)ts_host_select((int)value);
}

void ts_host_deselect(void) {
    unload();
    s_unit = -1;
}

int ts_host_selected(void) {
    /* The knob's answer, which is what the panel draws: between the turn and
     * the next block the new file is selected but not yet loaded. */
    return s_unit >= 0 ? s_unit : s_selected;
}

const ts_module_t *ts_host_module(void) {
    return s_mod;
}

void *ts_host_instance(void) {
    return s_inst;
}

int ts_host_ready(void) {
    return s_mod != NULL && s_inst != NULL;
}

int ts_host_is_wasm(void) {
#if defined(TS_HOST_WASM)
    return s_wasm != NULL;
#else
    return 0;
#endif
}

unsigned ts_host_failures(void) {
#if defined(TS_HOST_WASM)
    return s_wasm ? ts_wasm_unit_failures(s_wasm) : 0u;
#else
    return 0u;
#endif
}

/* ------------------------------------------------------------ slot values -- */

void ts_host_set_slot_max(int32_t max) {
    s_slot_max = max > 0 ? max : 1000;
}

void ts_host_set_env_bypass(int bypass) {
    s_env_bypass = bypass ? 1 : 0;
}

void ts_host_set_samplerate(uint32_t samplerate) {
    s_samplerate = samplerate;
}

int32_t ts_host_pos_to_value(int slot, int32_t pos) {
    const ts_host_entry_t *e = selected_entry();
    const ts_host_param_t *p;
    int32_t span;

    if (!e || slot < 0 || slot >= (int)e->num_params) return 0;
    p = &e->params[slot];
    span = (int32_t)p->max - (int32_t)p->min;
    if (pos < 0) pos = 0;
    if (pos > s_slot_max) pos = s_slot_max;
    if (span <= 0 || s_slot_max <= 0) return p->min;
    return (int32_t)p->min +
           (pos * span + s_slot_max / 2) / s_slot_max;
}

static int32_t value_to_pos(const ts_host_param_t *p, int32_t value) {
    int32_t span = (int32_t)p->max - (int32_t)p->min;

    if (span <= 0 || s_slot_max <= 0) return 0;
    if (value < p->min) value = p->min;
    if (value > p->max) value = p->max;
    return ((value - p->min) * s_slot_max + span / 2) / span;
}

void ts_host_slots_seed(void) {
    const ts_host_entry_t *e = selected_entry();
    int i;

    for (i = 0; i < TS_HOST_SLOTS; i++) {
        s_pos[i] = TS_HOST_SLOT_DECL_INIT;
        s_last_pos[i] = TS_HOST_SLOT_DECL_INIT;
        s_pending[i] = 0;
    }
    s_dirty = 0;
    if (!e) return;

    for (i = 0; i < (int)e->num_params && i < TS_HOST_SLOTS; i++) {
        s_pos[i] = value_to_pos(&e->params[i], e->params[i].init);
        s_last_pos[i] = s_pos[i];
        s_pending[i] = e->params[i].init;
    }
}

void ts_host_slot_set(int slot, int32_t pos) {
    const ts_host_entry_t *e = selected_entry();
    const ts_host_param_t *p;
    int32_t delta, index, next;

    if (!e || slot < 0 || slot >= TS_HOST_SLOTS) return;
    if (pos < 0) pos = 0;
    if (pos > s_slot_max) pos = s_slot_max;

    /* Inside the replay window a declared-init value is the part saying it has
     * nothing stored here; the file's own default stands. */
    if (s_replay && pos == TS_HOST_SLOT_DECL_INIT) return;

    if (slot >= (int)e->num_params) {
        /* Nothing under this knob: keep the position for the panel, but there
         * is no module parameter to push. */
        s_pos[slot] = pos;
        s_last_pos[slot] = pos;
        return;
    }

    p = &e->params[slot];

    /* A part's value is a position, not a gesture: place what it stands for,
     * and start the counting from where it was placed. */
    if (s_replay) {
        s_pos[slot] = pos;
        s_last_pos[slot] = pos;
        s_pending[slot] = ts_host_pos_to_value(slot, pos);
        s_dirty |= 1u << slot;
        return;
    }

    /* After the window every delivered position is the knob -- see
     * TS_HOST_TURN_UNIT.  A panel that repeats a position it already sent is
     * not a turn, and would otherwise walk the value on every redraw. */
    delta = pos - s_last_pos[slot];
    if (delta == 0) return;
    s_last_pos[slot] = pos;

    index = ts_host_pos_to_value(slot, s_pos[slot]);
    if (pos == 0 || pos == s_slot_max) {
        /* The ends of the travel are the ends of the range.  Counting rounds,
         * and a knob turned fully down has to read the parameter's minimum,
         * not nearly it -- and the position the panel reads back has to be the
         * end, or its own knob would stop short of its own stop. */
        next = pos == 0 ? (int32_t)p->min : (int32_t)p->max;
    } else if (delta > 0) {
        next = index + (delta + TS_HOST_TURN_UNIT - 1) / TS_HOST_TURN_UNIT;
    } else {
        next = index - ((-delta + TS_HOST_TURN_UNIT - 1) / TS_HOST_TURN_UNIT);
    }
    if (next < p->min) next = p->min;
    if (next > p->max) next = p->max;
    if (next == index) return;

    /* The value's own position, not the encoder's: the readout and the
     * module's value are read at this one. */
    s_pos[slot] = value_to_pos(p, next);
    s_pending[slot] = next;
    s_dirty |= 1u << slot;
}

int32_t ts_host_slot_get(int slot) {
    if (slot < 0 || slot >= TS_HOST_SLOTS) return 0;
    return s_pos[slot];
}

void ts_host_flush(void) {
    const ts_host_entry_t *e;
    uint32_t dirty;
    int i;

    /* Opening a file happens in ts_host_unit_set, on the thread that asked for
     * it.  What is left for the render thread is pushing values, which is one
     * table write per changed knob. */
    e = selected_entry();
    if (!e || !s_mod || !s_inst) return;
    dirty = s_dirty;
    if (dirty == 0u) return;
    s_dirty = 0u;
    for (i = 0; i < TS_HOST_SLOTS; i++) {
        if ((dirty & (1u << i)) && i < (int)e->num_params)
            s_mod->set_param(s_inst, (uint8_t)i, s_pending[i]);
    }
}

void ts_host_end_replay(void) {
    s_replay = 0;
}

/* --------------------------------------------------------------- readouts -- */

/* The device draws a parameter string in eight characters, and the slot's
 * header label ("P 1") says nothing about the hosted module, so the module's
 * name has to travel in the string.  Three characters of name, a space, and
 * the value is the budget rgntsynth (kSlotDisplayWidth / kSlotNameMax) and
 * rgplhost use; a value that needs the whole column takes it, and the name is
 * dropped rather than cut into the value.  The decision is made from the
 * widest value the parameter can produce, not from the current one, or the
 * name would appear and disappear as the knob turned. */
#define TS_HOST_STR_WIDTH 8u
#define TS_HOST_STR_NAME  3u

/* The module's word for a value, or NULL when it has none (or none that fits).
 * `width` excludes the terminator: the caller has already subtracted the name
 * and its space when it wants the word beside the name. */
static const char *value_words(int slot, int32_t value, uint8_t width) {
    if (!s_mod || slot < 0 || slot >= (int)s_mod->num_params) return NULL;
    if (!TS_MODULE_HAS_PARAM_STR(s_mod)) return NULL;
    return s_mod->param_str((uint8_t)slot, value, width);
}

const char *ts_host_slot_readout(int slot, int32_t pos, char *buf, uint32_t len) {
    const ts_host_entry_t *e = selected_entry();
    const ts_host_param_t *p;
    const char *words;
    char value[TS_READOUT_LEN];
    char lo[TS_READOUT_LEN];
    char hi[TS_READOUT_LEN];
    char name[TS_HOST_STR_NAME + 1u];
    int32_t native;
    size_t widest, n;

    if (!buf || len == 0u) return buf;
    if (!e || slot < 0 || slot >= (int)e->num_params) {
        snprintf(buf, len, "---");
        return buf;
    }
    p = &e->params[slot];
    native = ts_host_pos_to_value(slot, pos);

    n = strlen(p->name);
    if (n > TS_HOST_STR_NAME) n = TS_HOST_STR_NAME;
    memcpy(name, p->name, n);
    name[n] = '\0';
    while (n > 0u && name[n - 1u] == ' ') name[--n] = '\0';

    /* A module that names its values gets the name beside it when a word fits
     * in what the name leaves -- "WAV Sqr" -- and the whole column when only
     * the long form does: "Square".  Asking for the width is what lets the
     * module answer with its abbreviation rather than have the host cut one. */
    words = value_words(slot, native,
                        (uint8_t)(TS_HOST_STR_WIDTH -
                                  (n != 0u ? n + 1u : 0u)));
    if (words && words[0] != '\0' && n != 0u) {
        snprintf(buf, len, "%s %s", name, words);
        return buf;
    }
    words = value_words(slot, native, (uint8_t)TS_HOST_STR_WIDTH);
    if (words && words[0] != '\0') {
        snprintf(buf, len, "%s", words);
        return buf;
    }

    ts_value_str(value, sizeof value, native, NULL);
    ts_value_str(lo, sizeof lo, p->min, NULL);
    ts_value_str(hi, sizeof hi, p->max, NULL);
    widest = strlen(lo);
    if (strlen(hi) > widest) widest = strlen(hi);

    if (widest + 1u + TS_HOST_STR_NAME > TS_HOST_STR_WIDTH || n == 0u)
        snprintf(buf, len, "%s", value);
    else
        snprintf(buf, len, "%s %s", name, value);
    return buf;
}

const char *ts_host_unit_readout(int32_t value) {
    if (s_count <= 0) return "---";
    if (value < 0) value = 0;
    if (value >= s_count) value = s_count - 1;
    return s_entries[value].name;
}
