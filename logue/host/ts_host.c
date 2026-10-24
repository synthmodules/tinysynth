/*
 * ts_host.c - the loaded module, the knob positions, and the file scan.
 *
 * The unit is a *host*: it owns one tinysynth instance and points it at a file
 * the player chooses.  Everything the panel shows about a slot -- the name and
 * the value -- comes from the module's own descriptor, copied out of the file
 * when /Programs was scanned, so a readout never depends on the audio thread
 * having got round to a parameter change.
 *
 * The three rules this file exists to keep:
 *
 *   - scan once, because the runtime caches the `const char*` it is handed;
 *   - seed a slot from the file's declared default, because a hosted synth
 *     should come up sounding like its author set it up, not like nine knobs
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

#include "ts_elf.h"
#include "ts_readout.h"

#define TS_HOST_SUFFIX ".synthmodule"

/* The unit's statics, not the heap: a module instance is bounded by the ABI,
 * and the scan table is read once at init and never grows. */
static ts_host_entry_t s_entries[TS_HOST_MAX_FILES];
static int             s_count;
static int             s_scanned;

static char            s_dir[TS_HOST_PATH_LEN];
static char            s_platform_dir[TS_HOST_PATH_LEN];

static ts_elf_t       *s_img;
static const ts_module_t *s_mod;
static void           *s_inst;
static uint8_t         s_inst_mem[TS_MAX_INSTANCE_BYTES];
static int             s_selected = -1;

static int32_t         s_slot_max = 1000;
static int             s_env_bypass;
static uint32_t        s_samplerate;

/* Slot positions, and the native values waiting to go to the module. */
static int32_t         s_pos[TS_HOST_SLOTS];
static int32_t         s_pending[TS_HOST_SLOTS];
static uint32_t        s_dirty;
static int             s_replay;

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
 * means the render path never has to. */
static int module_ok(const ts_module_t *m) {
    return m != NULL &&
           TS_ABI_OK(m->abi_version) &&
           m->struct_size >= sizeof(ts_module_t) &&
           m->name != NULL &&
           m->params != NULL &&
           m->num_params <= TS_MAX_PARAMS &&
           m->instance_size <= TS_MAX_INSTANCE_BYTES &&
           m->init != NULL && m->reset != NULL &&
           m->render != NULL && m->render_voice != NULL &&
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

/* Read one file's identity and parameter table.  The module is loaded to do
 * it -- the table's name pointers are only valid once the relocations have
 * been applied -- and unmapped again, so a scan costs one load per file and
 * leaves nothing behind. */
static int read_entry(ts_host_entry_t *e, const char *file) {
    ts_elf_t *img;
    const ts_module_t *m;
    uint8_t i;

    memset(e, 0, sizeof *e);
    path_join(e->path, sizeof e->path, ts_host_dir(), file);

    img = ts_elf_open(e->path);
    if (!img) return 0;
    m = module_of(img);
    if (!module_ok(m)) {
        ts_elf_close(img);
        return 0;
    }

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
    ts_elf_close(img);
    return 1;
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

static void unload(void) {
    if (s_mod && s_inst) s_mod->reset(s_inst);
    s_mod = NULL;
    s_inst = NULL;
    if (s_img) ts_elf_close(s_img);
    s_img = NULL;
    s_selected = -1;
    s_dirty = 0;
}

static int load_index(int index) {
    const ts_host_entry_t *e;
    ts_elf_t *img;
    const ts_module_t *m;
    ts_desc_t d;
    uint8_t i;

    if (index < 0 || index >= s_count) return 0;
    e = &s_entries[index];

    img = ts_elf_open(e->path);
    if (!img) return 0;
    m = module_of(img);
    if (!module_ok(m)) {
        ts_elf_close(img);
        return 0;
    }

    memset(s_inst_mem, 0, sizeof s_inst_mem);
    d.samplerate = s_samplerate ? s_samplerate : 48000u;
    d.max_frames = (uint16_t)TS_MAX_FRAMES;
    d.input_channels = 0;
    d.output_channels = 1;
    if (m->init(s_inst_mem, &d) != 0) {
        ts_elf_close(img);
        return 0;
    }
    /* Push every declared default: an unpushed parameter reads as NaN, and a
     * module whose default is not zero would come up silent. */
    for (i = 0; i < m->num_params; i++)
        m->set_param(s_inst_mem, i, m->params[i].init);
    m->set_env_bypass(s_inst_mem, (uint8_t)(s_env_bypass ? 1 : 0));

    s_img = img;
    s_mod = m;
    s_inst = s_inst_mem;
    s_selected = index;
    s_replay = 1;
    ts_host_slots_seed();
    return 1;
}

int ts_host_select(int index) {
    if (index < 0 || index >= s_count) return 0;
    if (index == s_selected && s_mod && s_inst) return 1;
    unload();
    return load_index(index);
}

void ts_host_unit_set(int32_t value) {
    if (s_count <= 0) return;
    if (value < 0) value = 0;
    if (value >= s_count) value = s_count - 1;
    if ((int)value == s_selected && s_mod && s_inst) {
        /* The same file, named again: this is the replay's UNIT push, and the
         * window it opens is what tells a part's zeros from a knob. */
        s_replay = 1;
        return;
    }
    unload();
    (void)load_index((int)value);
}

void ts_host_deselect(void) {
    unload();
}

int ts_host_selected(void) {
    return s_selected;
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
        s_pending[i] = 0;
    }
    s_dirty = 0;
    if (!e) return;

    for (i = 0; i < (int)e->num_params && i < TS_HOST_SLOTS; i++) {
        s_pos[i] = value_to_pos(&e->params[i], e->params[i].init);
        s_pending[i] = e->params[i].init;
    }
}

void ts_host_slot_set(int slot, int32_t pos) {
    const ts_host_entry_t *e = selected_entry();

    if (!e || slot < 0 || slot >= TS_HOST_SLOTS) return;
    if (pos < 0) pos = 0;
    if (pos > s_slot_max) pos = s_slot_max;

    /* Inside the replay window a declared-init value is the part saying it has
     * nothing stored here; the file's own default stands. */
    if (s_replay && pos == TS_HOST_SLOT_DECL_INIT) return;

    s_pos[slot] = pos;
    if (slot < (int)e->num_params) {
        s_pending[slot] = ts_host_pos_to_value(slot, pos);
        s_dirty |= 1u << slot;
    }
}

int32_t ts_host_slot_get(int slot) {
    if (slot < 0 || slot >= TS_HOST_SLOTS) return 0;
    return s_pos[slot];
}

void ts_host_flush(void) {
    const ts_host_entry_t *e = selected_entry();
    uint32_t dirty;
    int i;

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

const char *ts_host_slot_readout(int slot, int32_t pos, char *buf, uint32_t len) {
    const ts_host_entry_t *e = selected_entry();
    const ts_host_param_t *p;
    char value[TS_READOUT_LEN];
    char lo[TS_READOUT_LEN];
    char hi[TS_READOUT_LEN];
    char name[TS_HOST_STR_NAME + 1u];
    size_t widest, n;

    if (!buf || len == 0u) return buf;
    if (!e || slot < 0 || slot >= (int)e->num_params) {
        snprintf(buf, len, "---");
        return buf;
    }
    p = &e->params[slot];
    ts_value_str(value, sizeof value, ts_host_pos_to_value(slot, pos), NULL);
    ts_value_str(lo, sizeof lo, p->min, NULL);
    ts_value_str(hi, sizeof hi, p->max, NULL);
    widest = strlen(lo);
    if (strlen(hi) > widest) widest = strlen(hi);

    if (widest + 1u + TS_HOST_STR_NAME > TS_HOST_STR_WIDTH) {
        snprintf(buf, len, "%s", value);
        return buf;
    }
    n = strlen(p->name);
    if (n > TS_HOST_STR_NAME) n = TS_HOST_STR_NAME;
    memcpy(name, p->name, n);
    name[n] = '\0';
    while (n > 0u && name[n - 1u] == ' ') name[--n] = '\0';
    if (n == 0u)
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
