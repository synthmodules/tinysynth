/*
 * unit.c - drumlogue synth unit that hosts a .synthmodule from /Programs.
 *
 * This is the drumlogue half of tinysynth's file host.  The unit itself is a
 * fixed shell -- one UNIT knob and nine slots -- and everything behind it is
 * whatever module the player put in /Programs: the UNIT knob's readout is the
 * module's own name, and P 1..P 9 are mapped onto its parameters, three knobs a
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
    if (!desc) return DL_ERR_UNDEF;
    if (desc->target != unit_header.target) return DL_ERR_TARGET;
    if (!DL_API_COMPAT(desc->api)) return DL_ERR_API;
    if (desc->samplerate != 48000u) return DL_ERR_SAMPLERATE;
    if (desc->output_channels != 2u) return DL_ERR_GEOMETRY;

    ts_host_set_slot_max(TH_SLOT_MAX);
    ts_host_set_env_bypass(0);
    ts_host_set_samplerate(desc->samplerate);
    ts_host_set_dir(TH_PROGRAMS_DIR);

    /* The scan happens once.  A file copied onto the device is picked up on
     * the next init, which is the point at which nobody holds the old names. */
    ts_host_scan();
    ts_host_select(0);
    ts_host_slots_seed();
    s_ready = 1;
    return DL_ERR_NONE;
}

TS_UNIT_EXPORT void unit_teardown(void) {
    s_ready = 0;
    ts_host_deselect();
}

TS_UNIT_EXPORT void unit_reset(void) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m) m->reset(ts_host_instance());
}

TS_UNIT_EXPORT void unit_resume(void) {}
TS_UNIT_EXPORT void unit_suspend(void) {}

/* ----------------------------------------------------------------- audio -- */

TS_UNIT_EXPORT void unit_render(const float *in, float *out, uint32_t frames) {
    const ts_module_t *m;
    void *inst;
    (void)in;

    if (!out) return;

    m = ts_host_module();
    inst = ts_host_instance();
    if (!s_ready || !m || !inst) {
        silence(out, frames);
        ts_host_end_replay();
        return;
    }

    /* A knob change is applied here, on the render thread, rather than in the
     * callback that delivered it. */
    ts_host_flush();

    while (frames) {
        uint32_t n = frames > TS_MAX_FRAMES ? TS_MAX_FRAMES : frames;
        uint32_t i;

        m->render(inst, s_scratch, n);
        for (i = 0; i < n; i++) {
            float v = (float)s_scratch[i] * (1.0f / 32768.0f);
            out[i * 2u] = v;
            out[i * 2u + 1u] = v;
        }
        out += n * 2u;
        frames -= n;
    }

    /* The replay landed before the first block; from here a zero is a knob. */
    ts_host_end_replay();
}

/* --------------------------------------------------------------- control -- */

TS_UNIT_EXPORT void unit_set_param_value(uint8_t id, int32_t value) {
    if (!s_ready) return;
    if (id == TH_UNIT_PARAM) {
        ts_host_unit_set(value);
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

TS_UNIT_EXPORT void unit_set_tempo(uint32_t tempo) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->set_tempo) m->set_tempo(ts_host_instance(), tempo);
}

TS_UNIT_EXPORT void unit_note_on(uint8_t note, uint8_t velocity) {
    const ts_module_t *m = ts_host_module();

    if (!s_ready || !m) return;
    ts_host_flush();
    m->note_on(ts_host_instance(), note, velocity);
}

TS_UNIT_EXPORT void unit_note_off(uint8_t note) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m) m->note_off(ts_host_instance(), note);
}

TS_UNIT_EXPORT void unit_gate_on(uint8_t velocity) {
    const ts_module_t *m = ts_host_module();

    if (!s_ready || !m) return;
    ts_host_flush();
    if (m->gate_on) m->gate_on(ts_host_instance(), velocity);
}

TS_UNIT_EXPORT void unit_gate_off(void) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->gate_off) m->gate_off(ts_host_instance());
}

TS_UNIT_EXPORT void unit_all_note_off(void) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m) m->all_notes_off(ts_host_instance());
}

TS_UNIT_EXPORT void unit_pitch_bend(uint16_t bend) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->pitch_bend) m->pitch_bend(ts_host_instance(), bend);
}

TS_UNIT_EXPORT void unit_channel_pressure(uint8_t pressure) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->channel_pressure)
        m->channel_pressure(ts_host_instance(), pressure);
}

TS_UNIT_EXPORT void unit_aftertouch(uint8_t note, uint8_t pressure) {
    const ts_module_t *m = ts_host_module();

    if (s_ready && m && m->aftertouch)
        m->aftertouch(ts_host_instance(), note, pressure);
}

TS_UNIT_EXPORT void unit_load_preset(uint8_t idx) { (void)idx; }
TS_UNIT_EXPORT uint8_t unit_get_preset_index(void) { return 0; }
TS_UNIT_EXPORT const char *unit_get_preset_name(uint8_t idx) {
    (void)idx;
    return 0;
}
