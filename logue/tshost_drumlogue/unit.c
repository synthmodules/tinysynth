/*
 * unit.c - drumlogue synth unit that hosts a .synthmodule from /Programs.
 *
 * This is the drumlogue half of tinysynth's file host.  The unit itself is a
 * fixed shell -- one UNIT knob and eight slots -- and everything behind it is
 * whatever module the player put in /Programs: the UNIT knob's readout is the
 * module's own name, and P 1..P 8 are mapped onto its parameters, three knobs a
 * page from page 2.  Nothing about a module is compiled in, so adding one to
 * the instrument is copying a file.
 *
 * The audio path is the module's own render(): the drumlogue owns the
 * envelope, so set_env_bypass(0).
 *
 * Build: bash logue/build-drumlogue.sh
 * Output: bin/tshost.drmlgunit
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <string.h>

#include "drumlogue_unit.h"
#include "tinysynth.h"
#include "ts_host.h"
#include "ts_readout.h"
#include "tshost_layout.h"

static int       s_ready;
static char      s_str[TH_NUM_PARAMS][TS_READOUT_LEN];
static ts_q15_t  s_scratch[TS_MAX_FRAMES];

/* ---------------------------------------------------------- diagnostics ---
 *
 * A device test is a round trip: build it, copy it in, play it, listen.  When
 * the answer is "no sound" that round trip is wasted unless the unit says what
 * it saw, so a TH_DIAG build (DIAG=1 to build-drumlogue.sh) writes the scan,
 * the selection, the cost of a block and every gate to a file the userfs
 * export shows.  The lines are bounded: a few per event, a handful per block
 * early on, and nothing per block after that, because this writer shares the
 * one core with the audio thread.  Every other build compiles none of it.
 */
#if defined(TH_DIAG)
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#define TH_LOG_PATH "/var/lib/drumlogued/userfs/Programs/tshost.log"

static FILE   *s_log;
static double  s_t0;

static double now_s(void) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void dlog(const char *fmt, ...) {
    va_list ap;

    if (!s_log) return;
    fprintf(s_log, "%9.1fms ", (now_s() - s_t0) * 1e3);
    va_start(ap, fmt);
    vfprintf(s_log, fmt, ap);
    va_end(ap);
    fputc('\n', s_log);
    fflush(s_log);
}

#define DLOG(...) dlog(__VA_ARGS__)
#else
#define DLOG(...) ((void)0)
#endif

/* ------------------------------------------ monophonic, on one thread ------
 *
 * The drumlogue drives a synth unit the way its own voice works: one gate at a
 * time, and the callback that renders is the one that is handed that gate.  The
 * unit is monophonic and everything behind it is, so there is nothing to hand
 * between threads: a control callback plays straight on the module the host has
 * loaded, and unit_render() renders the same instance.
 *
 * An earlier version queued those callbacks for the render thread to replay,
 * on the theory that the daemon delivered them from other threads.  It does
 * not, and the queue only moved the gate one block later -- and gave it a
 * place to be dropped.
 */
enum {
    EV_NOTE_ON,
    EV_NOTE_OFF,
    EV_GATE_ON,
    EV_GATE_OFF,
    EV_ALL_NOTES_OFF,
    EV_PITCH_BEND,
    EV_CHANNEL_PRESSURE,
    EV_AFTERTOUCH,
    EV_TEMPO,
    EV_RESET
};

static void play(uint8_t kind, uint8_t a, uint16_t b, uint32_t c) {
    const ts_module_t *m;
    void *inst;

    if (!s_ready) return;
    m = ts_host_module();
    inst = ts_host_instance();
    if (!m || !inst) return;

    switch (kind) {
    case EV_NOTE_ON:           m->note_on(inst, a, (uint8_t)b); break;
    case EV_NOTE_OFF:          m->note_off(inst, a); break;
    case EV_GATE_ON:           if (m->gate_on) m->gate_on(inst, a); break;
    case EV_GATE_OFF:          if (m->gate_off) m->gate_off(inst); break;
    case EV_ALL_NOTES_OFF:     m->all_notes_off(inst); break;
    case EV_PITCH_BEND:        if (m->pitch_bend) m->pitch_bend(inst, b); break;
    case EV_CHANNEL_PRESSURE:
        if (m->channel_pressure) m->channel_pressure(inst, a);
        break;
    case EV_AFTERTOUCH:
        if (m->aftertouch) m->aftertouch(inst, a, (uint8_t)b);
        break;
    case EV_TEMPO:             if (m->set_tempo) m->set_tempo(inst, c); break;
    case EV_RESET:             m->reset(inst); break;
    default:                   break;
    }
}

/* The SDK's unit.h declares this; the platform ABI copy this unit builds
 * against carries only the types, so it is declared where it is used. */
extern const unit_header_t unit_header;

static void silence(float *out, uint32_t frames) {
    uint32_t i;

    for (i = 0; i < frames * 2u; i++) out[i] = 0.0f;
}

/* ------------------------------------------------------------- metadata --- */

/* unit_header lives in header.c: it is the layout, not the code. */

/* ------------------------------------------------------------ lifecycle -- */

TS_UNIT_EXPORT int8_t unit_init(const unit_runtime_desc_t *desc) {
#if defined(TH_DIAG)
    static int opened;
    int i, n;
#endif

#if defined(TH_DIAG)
    s_t0 = now_s();
    s_log = fopen(TH_LOG_PATH, opened ? "a" : "w");
    opened = 1;
#endif
    if (!desc) return DL_ERR_UNDEF;
    DLOG("init: target=%u api=%u samplerate=%u frames=%u in=%u out=%u",
         (unsigned)desc->target, (unsigned)desc->api,
         (unsigned)desc->samplerate, (unsigned)desc->frames_per_buffer,
         (unsigned)desc->input_channels, (unsigned)desc->output_channels);
    if (desc->target != unit_header.target) {
        DLOG("refused: target");
        return DL_ERR_TARGET;
    }
    if (!DL_API_COMPAT(desc->api)) {
        DLOG("refused: api");
        return DL_ERR_API;
    }
    if (desc->samplerate != 48000u) {
        DLOG("refused: samplerate");
        return DL_ERR_SAMPLERATE;
    }
    if (desc->output_channels != 2u) {
        DLOG("refused: geometry");
        return DL_ERR_GEOMETRY;
    }

    /* A unit can be initialised again after a teardown; nothing left on the
     * module from the previous session may play in this one. */
    ts_host_set_slot_max(TH_SLOT_MAX);
    ts_host_set_env_bypass(0);
    ts_host_set_samplerate(desc->samplerate);
    ts_host_set_dir(TH_PROGRAMS_DIR);

    /* The scan happens once.  A file copied onto the device is picked up on
     * the next init, which is the point at which nobody holds the old names. */
    ts_host_scan();
#if defined(TH_DIAG)
    n = ts_host_count();
    DLOG("scan: %d module(s) in %s", n, ts_host_dir());
    for (i = 0; i < n; i++) {
        const ts_host_entry_t *e = ts_host_entry(i);

        DLOG("  [%d] %s (%u params)", i, e->name, (unsigned)e->num_params);
    }
    if (n == 0) DLOG("scan error: %s", ts_host_error());
#endif
#if defined(TH_DIAG)
    if (!ts_host_select(0)) {
        DLOG("select 0 refused: %s", ts_host_error());
    } else {
        const ts_host_entry_t *e = ts_host_entry(0);

        DLOG("selected 0: %s (%s), %u us/block warm", e ? e->name : "?",
             ts_host_is_wasm() ? "wasm" : "native", ts_host_warm_us());
    }
#else
    (void)ts_host_select(0);
#endif
    ts_host_slots_seed();
    s_ready = 1;
    DLOG("ready");
    return DL_ERR_NONE;
}

TS_UNIT_EXPORT void unit_teardown(void) {
    DLOG("teardown");
    s_ready = 0;
    ts_host_deselect();
}

TS_UNIT_EXPORT void unit_reset(void) {
    play(EV_RESET, 0, 0, 0);
}

TS_UNIT_EXPORT void unit_resume(void) { DLOG("resume"); }
TS_UNIT_EXPORT void unit_suspend(void) { DLOG("suspend"); }

/* ----------------------------------------------------------------- audio -- */

TS_UNIT_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    const ts_module_t *m;
    void *inst;
#if defined(TH_DIAG)
    double t_enter = now_s();
    uint32_t nframes = frames;
    static unsigned long blocks;
    static double sum_us, max_us;
    static float peak;
    static int first_logged, null_logged;
    static const ts_module_t *last_mod;
    static unsigned last_fail;
#endif
    (void)in;

#if defined(TH_DIAG)
    {
        static unsigned calls;

        if (calls < 32u) DLOG("render call %u: frames=%u", calls, nframes);
        calls++;
    }
#endif

    if (!out) return;

    if (!s_ready) {
        silence(out, frames);
        ts_host_end_replay();
        return;
    }

    /* A knob change -- including the UNIT knob's selection, which replaces the
     * module -- is applied here, on the render thread, rather than in the
     * callback that delivered it.  The module and instance are read after it,
     * because the flush may have just replaced both. */
    ts_host_flush();

    m = ts_host_module();
    inst = ts_host_instance();
    if (!m || !inst) {
        silence(out, frames);
        ts_host_end_replay();
#if defined(TH_DIAG)
        if (!null_logged) {
            null_logged = 1;
            DLOG("render: called with no module loaded (%lu blocks)", blocks);
        }
#endif
        return;
    }

#if defined(TH_DIAG)
    if (m != last_mod) {
        last_mod = m;
        DLOG("render: module now '%s' (%s)", m->name,
             ts_host_is_wasm() ? "wasm" : "native");
    }
#endif

    while (frames) {
        uint32_t n = frames > TS_MAX_FRAMES ? TS_MAX_FRAMES : frames;
        uint32_t i;

        m->render(inst, s_scratch, n);
        for (i = 0; i < n; i++) {
            float v = (float)s_scratch[i] * (1.0f / 32768.0f);
            out[i * 2u] = v;
            out[i * 2u + 1u] = v;
#if defined(TH_DIAG)
            {
                float a = v < 0.0f ? -v : v;

                if (a > peak) peak = a;
            }
#endif
        }
        out += n * 2u;
        frames -= n;
    }

    /* The replay landed before the first block; from here a zero is a knob. */
    ts_host_end_replay();

#if defined(TH_DIAG)
    /* What the audio thread actually spent, against the 1.333 ms the whole
     * instrument gets: "avg" says whether the interpreter fits, "max" whether
     * anything spiked past the deadline. */
    {
        double us = (now_s() - t_enter) * 1e6;
        unsigned fail = ts_host_failures();

        blocks++;
        sum_us += us;
        if (us > max_us) max_us = us;
        if (!first_logged) {
            first_logged = 1;
            DLOG("render: first block, %u frames, %.1f us", nframes, us);
        } else if (blocks == 64ul || blocks == 512ul || blocks == 4096ul ||
                   (blocks % 16384ul) == 0ul) {
            DLOG("render: blocks=%lu avg=%.1f us max=%.1f us peak=%.3f",
                 blocks, sum_us / (double)blocks, max_us, (double)peak);
        }
        if (fail != last_fail) {
            last_fail = fail;
            DLOG("render: module call trapped (%u in a row): %s", fail,
                 ts_host_error());
        }
    }
#endif
}

/* --------------------------------------------------------------- control -- */

TS_UNIT_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    if (!s_ready) return;
    if (id == TH_UNIT_PARAM) {
        DLOG("unit knob -> %d (loaded %d)", (int)value, ts_host_selected());
        ts_host_unit_set(value);
        DLOG("unit knob -> %d loaded %d: %s, %u us/block warm", (int)value,
             ts_host_selected(), ts_host_ready() ? "ok" : "nothing",
             ts_host_warm_us());
        return;
    }
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS)
        ts_host_slot_set((int)(id - TH_SLOT_FIRST), value);
}

TS_UNIT_EXPORT int32_t unit_get_param_value(uint8_t id) {
    if (id == TH_UNIT_PARAM) {
        int sel = ts_host_selected();
        return sel < 0 ? 0 : sel;
    }
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS)
        return ts_host_slot_get((int)(id - TH_SLOT_FIRST));
    return id < (uint8_t)unit_header.num_params
               ? unit_header.params[id].init
               : 0;
}

/* The readout the panel draws under a knob.  The string REPLACES the number,
 * so the module's own parameter name has to be in it; the UNIT knob shows the
 * module's name.
 *
 * A slot is read at the position the unit is holding, not at the value the
 * panel passes: a slot counts the encoder's positions, so the encoder's
 * position and the value's position are not the same number (see
 * ts_host_slot_set), and the string has to name the value the module was
 * actually given. */
TS_UNIT_EXPORT const char *unit_get_param_str_value(uint8_t id, int32_t value) {
    if (id == TH_UNIT_PARAM) return ts_host_unit_readout(value);
    if (id >= TH_SLOT_FIRST && id < TH_SLOT_FIRST + TH_SLOTS) {
        int slot = (int)(id - TH_SLOT_FIRST);

        return ts_host_slot_readout(slot, ts_host_slot_get(slot),
                                    s_str[id], sizeof s_str[id]);
    }
    return 0;
}

TS_UNIT_EXPORT const uint8_t *unit_get_param_bmp_value(uint8_t id,
                                                       int32_t value) {
    (void)id;
    (void)value;
    return 0;
}

/* Recorded, never played here: these callbacks arrive on control threads, and
 * a module instance may be executing in unit_render() on the audio thread.
 * unit_render() plays the queue before its next block. */

TS_UNIT_EXPORT void unit_set_tempo(uint32_t tempo) {
    play(EV_TEMPO, 0, 0, tempo);
}

TS_UNIT_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    play(EV_NOTE_ON, note, velocity, 0);
#if defined(TH_DIAG)
    {
        static unsigned n;

        if (n < 8u || (n % 256u) == 0u)
            DLOG("note_on %u vel %u", (unsigned)note, (unsigned)velocity);
        n++;
    }
#endif
}

TS_UNIT_EXPORT void unit_note_off(uint8_t note) {
    play(EV_NOTE_OFF, note, 0, 0);
}

TS_UNIT_EXPORT void unit_gate_on(uint8_t velocity) {
    play(EV_GATE_ON, velocity, 0, 0);
#if defined(TH_DIAG)
    {
        static unsigned n;

        if (!s_ready) DLOG("gate_on %u dropped: not ready", (unsigned)velocity);
        else if (n < 16u || (n % 256u) == 0u)
            DLOG("gate_on %u", (unsigned)velocity);
        n++;
    }
#endif
}

TS_UNIT_EXPORT void unit_gate_off(void) {
    play(EV_GATE_OFF, 0, 0, 0);
}

TS_UNIT_EXPORT void unit_all_note_off(void) {
    play(EV_ALL_NOTES_OFF, 0, 0, 0);
}

TS_UNIT_EXPORT void unit_pitch_bend(uint16_t bend) {
    play(EV_PITCH_BEND, 0, bend, 0);
}

TS_UNIT_EXPORT void unit_channel_pressure(uint8_t pressure) {
    play(EV_CHANNEL_PRESSURE, pressure, 0, 0);
}

TS_UNIT_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    play(EV_AFTERTOUCH, note, pressure, 0);
}

TS_UNIT_EXPORT void unit_load_preset(uint8_t idx) { (void)idx; }
TS_UNIT_EXPORT uint8_t unit_get_preset_index(void) { return 0; }
TS_UNIT_EXPORT const char *unit_get_preset_name(uint8_t idx) {
    (void)idx;
    return 0;
}
