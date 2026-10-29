/*
 * ts_wasm_module.c - run a portable module as a ts_module_t.
 *
 * The module is a wasm32 file with no imports (see wrap/wasm/ts_wasm.h), built
 * as <name>-wasm.synthmodule.  This
 * file embeds WAMR's interpreter, reads the pointer-free descriptor out of
 * linear memory, and exposes the ordinary tinysynth vtable to the host unit.
 * Every string is copied into host memory; every offset the module reports is
 * validated before it is followed.
 *
 * The host loads one module at a time, so param_str() -- the one vtable
 * callback that does not receive `self` -- remembers the current unit.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "ts_wasm_module.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wasm_export.h"

#include "ts_wasm.h"

#define TS_WASM_STRING_MAX 32
#define TS_WASM_STACK_SIZE (64u * 1024u)

struct ts_wasm_unit {
    wasm_module_t      module;
    wasm_module_inst_t inst;
    wasm_exec_env_t    env;
    uint8_t           *image;

    ts_wasm_info_t     info;
    char               name[TS_WASM_STRING_MAX];
    ts_param_t         params[TS_MAX_PARAMS];
    char               param_name[TS_MAX_PARAMS][TS_WASM_STRING_MAX];

    ts_q15_t          *audio;
    uint32_t           audio_frames;

    wasm_function_inst_t fn_info_ptr;
    wasm_function_inst_t fn_init;
    wasm_function_inst_t fn_reset;
    wasm_function_inst_t fn_render;
    wasm_function_inst_t fn_set_param;
    wasm_function_inst_t fn_get_param;
    wasm_function_inst_t fn_note_on;
    wasm_function_inst_t fn_note_off;
    wasm_function_inst_t fn_all_notes_off;
    wasm_function_inst_t fn_voice_on;
    wasm_function_inst_t fn_voice_off;
    wasm_function_inst_t fn_voice_pitch;
    wasm_function_inst_t fn_pitch_bend;
    wasm_function_inst_t fn_channel_pressure;
    wasm_function_inst_t fn_aftertouch;
    wasm_function_inst_t fn_gate_on;
    wasm_function_inst_t fn_gate_off;
    wasm_function_inst_t fn_set_tempo;
    wasm_function_inst_t fn_set_env_bypass;
    wasm_function_inst_t fn_param_str;

    char               strbuf[TS_WASM_STRING_MAX];
    uint8_t            failed;          /* consecutive trapped calls */
    ts_module_t        vtable;
};

static char            s_error[256] = "no wasm error";
static int             s_runtime_ready;
static ts_wasm_unit_t *s_param_unit;

/* One instance, one call at a time -- and the drumlogue makes one call at a
 * time: the unit is monophonic and the daemon hands it its callbacks on one
 * thread, so the interpreter state is never entered twice.  Nothing is
 * serialized here, because there is nothing to serialize.
 */

static void set_error(const char *what, const char *detail) {
    snprintf(s_error, sizeof s_error, "%s%s%s", what ? what : "",
             detail ? ": " : "", detail ? detail : "");
}

static int runtime_init(void) {
    RuntimeInitArgs args;

    if (s_runtime_ready) return 1;
    memset(&args, 0, sizeof args);
    args.mem_alloc_type = Alloc_With_System_Allocator;
    if (!wasm_runtime_full_init(&args)) {
        set_error("WAMR init failed", NULL);
        return 0;
    }
    s_runtime_ready = 1;
    return 1;
}

static int read_file(const char *path, uint8_t **buf, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    long n;

    if (!f) { set_error("cannot open", path); return 0; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("seek failed", path); return 0; }
    n = ftell(f);
    if (n <= 0) { fclose(f); set_error("empty file", path); return 0; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); set_error("seek failed", path); return 0; }
    *buf = (uint8_t *)malloc((size_t)n);
    if (!*buf) { fclose(f); set_error("out of memory", NULL); return 0; }
    if (fread(*buf, 1, (size_t)n, f) != (size_t)n) {
        free(*buf);
        fclose(f);
        set_error("read failed", path);
        return 0;
    }
    fclose(f);
    *size = (uint32_t)n;
    return 1;
}

static void *app_ptr(ts_wasm_unit_t *u, uint32_t off, uint32_t len) {
    if (off == 0u || len == 0u) return NULL;
    if (!wasm_runtime_validate_app_addr(u->inst, off, len)) return NULL;
    return wasm_runtime_addr_app_to_native(u->inst, off);
}

static int app_string(ts_wasm_unit_t *u, uint32_t off, char *out, size_t size) {
    size_t i;

    if (size == 0u) return 0;
    for (i = 0; i + 1u < size; i++) {
        const char *p = (const char *)app_ptr(u, off + (uint32_t)i, 1u);
        if (!p) return 0;
        out[i] = *p;
        if (out[i] == '\0') return 1;
    }
    out[size - 1u] = '\0';
    return 1;
}

static wasm_function_inst_t lookup(ts_wasm_unit_t *u, const char *name) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(u->inst, name);
    if (!fn) set_error("module does not export", name);
    return fn;
}

/* Calls with up to three arguments.  The result, if any, comes back in
 * argv[0] as WAMR defines.  A trap leaves the unit marked failed by WAMR's own
 * exception state; the caller sees zero and the host's render path goes quiet.
 *
 * A trap is reported and counted, and the next call is made anyway: a trap
 * used to stop the instance for good, which turned one bad block into a unit
 * that never played again. */
static int invoke(ts_wasm_unit_t *u, wasm_function_inst_t fn,
                  uint32_t argc, uint32_t *argv) {
    int ok;

    if (!fn || !u->env) return 0;

    ok = wasm_runtime_call_wasm(u->env, fn, argc, argv);
    if (ok) {
        u->failed = 0;
    } else {
        if (u->failed < 0xFFu) u->failed++;
        set_error("wasm call failed", wasm_runtime_get_exception(u->inst));
    }
    return ok;
}

static uint32_t call(ts_wasm_unit_t *u, wasm_function_inst_t fn,
                     uint32_t argc, uint32_t *argv) {
    if (!invoke(u, fn, argc, argv)) return 0;
    return argv[0];
}

static uint32_t call0(ts_wasm_unit_t *u, wasm_function_inst_t fn) {
    uint32_t argv[1] = {0};
    return call(u, fn, 0, argv);
}

static uint32_t call1(ts_wasm_unit_t *u, wasm_function_inst_t fn, uint32_t a) {
    uint32_t argv[1] = {a};
    return call(u, fn, 1, argv);
}

static uint32_t call2(ts_wasm_unit_t *u, wasm_function_inst_t fn,
                      uint32_t a, uint32_t b) {
    uint32_t argv[2] = {a, b};
    return call(u, fn, 2, argv);
}

static uint32_t call3(ts_wasm_unit_t *u, wasm_function_inst_t fn,
                      uint32_t a, uint32_t b, uint32_t c) {
    uint32_t argv[3] = {a, b, c};
    return call(u, fn, 3, argv);
}

/* ------------------------------------------------------------- vtable ----- */

static int8_t wasm_init(void *self, const ts_desc_t *desc) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    uint32_t sr = desc ? desc->samplerate : 48000u;
    uint32_t frames = desc ? desc->max_frames : TS_MAX_FRAMES;
    uint32_t argv[2];

    if (frames == 0u || frames > TS_MAX_FRAMES) frames = TS_MAX_FRAMES;
    argv[0] = sr;
    argv[1] = frames;
    return invoke(u, u->fn_init, 2, argv) ? (int8_t)argv[0] : (int8_t)-1;
}

static void wasm_reset(void *self) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call0(u, u->fn_reset);
}

static void wasm_render(void *self, ts_q15_t *out, uint32_t frames) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    uint32_t n, i;
    uint32_t argv[1];

    if (!out || frames == 0u) return;
    n = frames;
    if (n > u->audio_frames) n = u->audio_frames;
    if (n > u->info.max_frames) n = u->info.max_frames;

    /* A trap must be silence, not the previous block left in the module's
     * buffer.  The module clamps to its own max_frames; n is already within
     * it, so every sample below is one this call wrote. */
    argv[0] = n;
    if (invoke(u, u->fn_render, 1, argv)) {
        for (i = 0; i < n; i++) out[i] = u->audio[i];
    } else {
        n = 0;
    }
    for (i = n; i < frames; i++) out[i] = 0;
}

static void wasm_set_param(void *self, uint8_t id, int32_t value) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call2(u, u->fn_set_param, id, (uint32_t)value);
}

static int32_t wasm_get_param(void *self, uint8_t id) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    return (int32_t)call1(u, u->fn_get_param, id);
}

static void wasm_note_on(void *self, uint8_t note, uint8_t velocity) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call2(u, u->fn_note_on, note, velocity);
}

static void wasm_note_off(void *self, uint8_t note) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_note_off, note);
}

static void wasm_all_notes_off(void *self) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call0(u, u->fn_all_notes_off);
}

static void wasm_voice_on(void *self, uint8_t voice, uint8_t note,
                          uint8_t velocity) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call3(u, u->fn_voice_on, voice, note, velocity);
}

static void wasm_voice_off(void *self, uint8_t voice) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_voice_off, voice);
}

static void wasm_voice_pitch(void *self, uint8_t voice, uint32_t note_q16) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call2(u, u->fn_voice_pitch, voice, note_q16);
}

static void wasm_pitch_bend(void *self, uint16_t bend) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_pitch_bend, bend);
}

static void wasm_channel_pressure(void *self, uint8_t pressure) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_channel_pressure, pressure);
}

static void wasm_aftertouch(void *self, uint8_t note, uint8_t pressure) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call2(u, u->fn_aftertouch, note, pressure);
}

static void wasm_gate_on(void *self, uint8_t velocity) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_gate_on, velocity);
}

static void wasm_gate_off(void *self) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call0(u, u->fn_gate_off);
}

static void wasm_set_tempo(void *self, uint32_t tempo) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_set_tempo, tempo);
}

static void wasm_set_env_bypass(void *self, uint8_t bypass) {
    ts_wasm_unit_t *u = (ts_wasm_unit_t *)self;
    call1(u, u->fn_set_env_bypass, bypass);
}

/* No `self`: the current unit is the only one loaded.  The module writes its
 * answer into linear memory and returns the offset, so the word is copied into
 * host memory before the next call can overwrite it. */
static const char *wasm_param_str(uint8_t id, int32_t value, uint8_t width) {
    ts_wasm_unit_t *u;
    const char *ret = NULL;
    uint32_t off;

    u = s_param_unit;
    if (u && u->fn_param_str && u->failed < 3u) {
        off = call3(u, u->fn_param_str, id, (uint32_t)value, width);
        if (off != 0u && app_string(u, off, u->strbuf, sizeof u->strbuf) &&
            u->strbuf[0] != '\0')
            ret = u->strbuf;
    }
    return ret;
}

/* ---------------------------------------------------------------- open ---- */

static void close_unit(ts_wasm_unit_t *u) {
    if (!u) return;
    if (s_param_unit == u) s_param_unit = NULL;
    if (u->env) wasm_runtime_destroy_exec_env(u->env);
    if (u->inst) wasm_runtime_deinstantiate(u->inst);
    if (u->module) wasm_runtime_unload(u->module);
    free(u->image);
    u->env = NULL;
    u->inst = NULL;
    u->module = NULL;
    u->image = NULL;
    free(u);
}

ts_wasm_unit_t *ts_wasm_unit_open(const char *path) {
    ts_wasm_unit_t *u;
    char err[128];
    uint32_t info_off, i;

    if (!path || !path[0]) { set_error("no path", NULL); return NULL; }
    if (!runtime_init()) return NULL;

    u = (ts_wasm_unit_t *)calloc(1, sizeof *u);
    if (!u) { set_error("out of memory", NULL); return NULL; }

    {
        uint32_t size = 0;
        if (!read_file(path, &u->image, &size)) { close_unit(u); return NULL; }
        u->module = wasm_runtime_load(u->image, size, err, sizeof err);
    }
    if (!u->module) { set_error("load failed", err); close_unit(u); return NULL; }

    u->inst = wasm_runtime_instantiate(u->module, TS_WASM_STACK_SIZE, 0u,
                                       err, sizeof err);
    if (!u->inst) { set_error("instantiate failed", err); close_unit(u); return NULL; }

    u->env = wasm_runtime_create_exec_env(u->inst, TS_WASM_STACK_SIZE);
    if (!u->env) { set_error("exec env failed", NULL); close_unit(u); return NULL; }

    u->fn_info_ptr = lookup(u, "ts_wasm_info_ptr");
    u->fn_init = lookup(u, "ts_wasm_init");
    u->fn_reset = lookup(u, "ts_wasm_reset");
    u->fn_render = lookup(u, "ts_wasm_render");
    u->fn_set_param = lookup(u, "ts_wasm_set_param");
    u->fn_get_param = lookup(u, "ts_wasm_get_param");
    u->fn_param_str = lookup(u, "ts_wasm_param_str");
    u->fn_note_on = lookup(u, "ts_wasm_note_on");
    u->fn_note_off = lookup(u, "ts_wasm_note_off");
    u->fn_all_notes_off = lookup(u, "ts_wasm_all_notes_off");
    u->fn_voice_on = lookup(u, "ts_wasm_voice_on");
    u->fn_voice_off = lookup(u, "ts_wasm_voice_off");
    u->fn_voice_pitch = lookup(u, "ts_wasm_voice_pitch");
    u->fn_pitch_bend = lookup(u, "ts_wasm_pitch_bend");
    u->fn_channel_pressure = lookup(u, "ts_wasm_channel_pressure");
    u->fn_aftertouch = lookup(u, "ts_wasm_aftertouch");
    u->fn_gate_on = lookup(u, "ts_wasm_gate_on");
    u->fn_gate_off = lookup(u, "ts_wasm_gate_off");
    u->fn_set_tempo = lookup(u, "ts_wasm_set_tempo");
    u->fn_set_env_bypass = lookup(u, "ts_wasm_set_env_bypass");
    if (!u->fn_init || !u->fn_reset || !u->fn_render || !u->fn_set_param ||
        !u->fn_get_param || !u->fn_note_on || !u->fn_note_off ||
        !u->fn_all_notes_off || !u->fn_set_env_bypass) {
        close_unit(u);
        return NULL;
    }

    info_off = call0(u, u->fn_info_ptr);
    {
        const ts_wasm_info_t *ip =
            (const ts_wasm_info_t *)app_ptr(u, info_off,
                                            (uint32_t)sizeof(ts_wasm_info_t));
        if (!ip) { set_error("no readable descriptor", NULL); close_unit(u); return NULL; }
        memcpy(&u->info, ip, sizeof u->info);
    }
    if (u->info.magic != TS_WASM_MAGIC) {
        set_error("not a tinysynth wasm module", NULL); close_unit(u); return NULL;
    }
    if ((u->info.abi_version >> 16) != (TS_WASM_ABI_VERSION >> 16)) {
        set_error("wasm ABI is not 1.x", NULL); close_unit(u); return NULL;
    }
    if (u->info.struct_size < (uint32_t)sizeof(ts_wasm_info_t) ||
        u->info.num_params > TS_MAX_PARAMS ||
        u->info.audio_frames == 0u ||
        u->info.audio_frames > TS_MAX_FRAMES) {
        set_error("descriptor is out of range", NULL); close_unit(u); return NULL;
    }
    /* The wrapper declares at most TS_MAX_FRAMES; a module that does not is
     * read as the ABI's own limit rather than trusted with a larger block. */
    if (u->info.max_frames == 0u || u->info.max_frames > TS_MAX_FRAMES)
        u->info.max_frames = TS_MAX_FRAMES;
    if (!app_string(u, u->info.name, u->name, sizeof u->name)) {
        set_error("module name is outside linear memory", NULL);
        close_unit(u);
        return NULL;
    }
    if (u->info.num_params != 0u &&
        !app_ptr(u, u->info.params,
                 u->info.num_params * (uint32_t)sizeof(ts_wasm_param_t))) {
        set_error("parameter table is outside linear memory", NULL);
        close_unit(u);
        return NULL;
    }
    u->audio = (ts_q15_t *)app_ptr(u, u->info.audio,
                                   u->info.audio_frames *
                                       (uint32_t)sizeof(ts_q15_t));
    if (!u->audio) {
        set_error("audio buffer is outside linear memory", NULL);
        close_unit(u);
        return NULL;
    }
    u->audio_frames = u->info.audio_frames;

    for (i = 0; i < u->info.num_params; i++) {
        uint32_t off = u->info.params + i * (uint32_t)sizeof(ts_wasm_param_t);
        const ts_wasm_param_t *p =
            (const ts_wasm_param_t *)app_ptr(u, off,
                                             (uint32_t)sizeof(ts_wasm_param_t));
        if (!p) {
            set_error("parameter is outside linear memory", NULL);
            close_unit(u);
            return NULL;
        }
        u->params[i].min = (int16_t)p->min;
        u->params[i].max = (int16_t)p->max;
        u->params[i].center = (int16_t)p->center;
        u->params[i].init = (int16_t)p->init;
        u->params[i].type = (uint8_t)p->type;
        u->params[i].frac = 0;
        if (!app_string(u, p->name, u->param_name[i], sizeof u->param_name[i])) {
            set_error("parameter name is outside linear memory", NULL);
            close_unit(u);
            return NULL;
        }
        u->params[i].name = u->param_name[i];
    }

    memset(&u->vtable, 0, sizeof u->vtable);
    u->vtable.abi_version = TS_ABI_VERSION;
    u->vtable.struct_size = (uint32_t)sizeof(ts_module_t);
    u->vtable.name = u->name;
    u->vtable.num_params = (uint8_t)u->info.num_params;
    u->vtable.max_voices = (uint8_t)u->info.max_voices;
    u->vtable.max_frames = (uint16_t)u->info.max_frames;
    u->vtable.params = u->params;
    u->vtable.instance_size = u->info.instance_size;
    u->vtable.init = wasm_init;
    u->vtable.reset = wasm_reset;
    u->vtable.render = wasm_render;
    u->vtable.render_voice = NULL;
    u->vtable.set_param = wasm_set_param;
    u->vtable.get_param = wasm_get_param;
    u->vtable.note_on = wasm_note_on;
    u->vtable.note_off = wasm_note_off;
    u->vtable.all_notes_off = wasm_all_notes_off;
    u->vtable.voice_on = wasm_voice_on;
    u->vtable.voice_off = wasm_voice_off;
    u->vtable.voice_pitch = wasm_voice_pitch;
    u->vtable.pitch_bend = wasm_pitch_bend;
    u->vtable.channel_pressure = wasm_channel_pressure;
    u->vtable.aftertouch = wasm_aftertouch;
    u->vtable.gate_on = wasm_gate_on;
    u->vtable.gate_off = wasm_gate_off;
    u->vtable.set_tempo = wasm_set_tempo;
    u->vtable.set_env_bypass = wasm_set_env_bypass;
    u->vtable.param_str = wasm_param_str;

    s_param_unit = u;
    return u;
}

const ts_module_t *ts_wasm_unit_module(const ts_wasm_unit_t *unit) {
    return unit ? &unit->vtable : NULL;
}

void *ts_wasm_unit_instance(ts_wasm_unit_t *unit) {
    return unit;
}

void ts_wasm_unit_close(ts_wasm_unit_t *unit) {
    close_unit(unit);
}

const char *ts_wasm_unit_error(void) {
    return s_error;
}

unsigned ts_wasm_unit_failures(const ts_wasm_unit_t *unit) {
    return unit ? (unsigned)unit->failed : 0u;
}
