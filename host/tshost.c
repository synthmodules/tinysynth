/*
 * tshost.c - offline host for a chain of .synthmodule files.
 *
 * Loads modules with dlopen and connects them in argument order: node 0's
 * output bus feeds node 1's input bus, and so on. The first node is normally
 * a synth module (no audio input). Effect modules (render_fx) can follow.
 * One module works as before.
 *
 * Audio moves on Q15 buses: in_channels/out_channels interleaved samples.
 * A synth module has no input, so the host gives it silence. An effect module
 * reads the bus from the previous node. Notes are not a bus: the host calls
 * note_on() on the first module that takes notes.
 *
 * Plays one note and writes a stereo 16-bit WAV, or prints peak/RMS.
 * This is the "loads like dlsynth" side of the ABI.
 *
 * Build: make host
 * Use:   ./build/tiny/host/tshost build/tiny/host/tiny-x86_64.synthmodule \
 *            build/drive/host/drive-x86_64.synthmodule --out chain.wav
 *        (the arch suffix is HOST_ARCH, from the compiler's target triple)
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tinysynth.h"

/* Largest chain. Bounds the per-node buffers (two buses each). */
#define TS_MAX_CHAIN 8u

typedef struct ts_node {
    const char        *path;
    void              *handle;
    const ts_module_t *m;
    void              *inst;
    void              *scratch;
    uint8_t            in_ch;
    uint8_t            out_ch;

    int32_t            override_value[TS_MAX_PARAMS];
    uint8_t            have_override[TS_MAX_PARAMS];

    ts_q15_t           in[TS_MAX_FRAMES * TS_MAX_CHANNELS];
    ts_q15_t           out[TS_MAX_FRAMES * TS_MAX_CHANNELS];
} ts_node_t;

static void put_u16(FILE *f, uint16_t v) {
    fputc(v & 0xFF, f);
    fputc((v >> 8) & 0xFF, f);
}

static void put_u32(FILE *f, uint32_t v) {
    fputc(v & 0xFF, f);
    fputc((v >> 8) & 0xFF, f);
    fputc((v >> 16) & 0xFF, f);
    fputc((v >> 24) & 0xFF, f);
}

static void put_tag(FILE *f, const char *s) {
    while (*s) fputc(*s++, f);
}

static void wav_header(FILE *f, uint32_t frames, uint32_t sr) {
    uint32_t data = frames * 4u;   /* stereo, 16-bit */
    put_tag(f, "RIFF"); put_u32(f, 36u + data); put_tag(f, "WAVE");
    put_tag(f, "fmt "); put_u32(f, 16u);
    put_u16(f, 1u); put_u16(f, 2u);
    put_u32(f, sr); put_u32(f, sr * 4u);
    put_u16(f, 4u); put_u16(f, 16u);
    put_tag(f, "data"); put_u32(f, data);
}

static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s <module> [<module> ...] [options]\n"
        "  Modules form a chain: each output feeds the next input. The first\n"
        "  is normally a synth module. Effect modules may follow it.\n"
        "  --list              print each module's parameter table\n"
        "  --out <file.wav>    write a stereo 16-bit WAV\n"
        "  --note <0..127>     note for the first module that takes notes\n"
        "                      (default 60)\n"
        "  --vel <0..127>      velocity (default 100)\n"
        "  --seconds <n>       render length (default 1.0)\n"
        "  --sr <n>            sample rate (default 48000)\n"
        "  --block <n>         block size (default 64, max %u)\n"
        "  --param <id=value>  set a parameter on the first module\n"
        "  --param <node:id=value>  set one on another module\n",
        argv0, TS_MAX_FRAMES);
}

static void die(const char *msg, const char *arg) {
    fprintf(stderr, "tshost: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
    exit(1);
}

/* Copy the previous bus to this node's input. Mono out feeds both sides.
 * Stereo out is averaged to mono. No input: nothing to do. */
static void feed(const ts_node_t *src, ts_node_t *dst, uint32_t frames) {
    uint32_t f;
    uint8_t ch;

    if (dst->in_ch == 0u) return;
    for (f = 0; f < frames; f++) {
        for (ch = 0; ch < dst->in_ch; ch++) {
            int32_t s;

            if (src->out_ch == dst->in_ch)
                s = src->out[f * src->out_ch + ch];
            else if (src->out_ch == 1u)
                s = src->out[f];
            else
                s = (src->out[f * 2u] + src->out[f * 2u + 1u]) >> 1;
            dst->in[f * dst->in_ch + ch] = (ts_q15_t)s;
        }
    }
}

static void load_node(ts_node_t *nd) {
    const ts_module_t *(*entry)(void);
    const ts_module_t *m;

    nd->handle = dlopen(nd->path, RTLD_NOW | RTLD_LOCAL);
    if (!nd->handle) die("dlopen failed", dlerror());
    *(void **)(&entry) = dlsym(nd->handle, "ts_module");
    if (!entry) die("no ts_module symbol", dlerror());
    m = entry();
    if (!m) die("ts_module returned NULL", nd->path);
    if (!TS_ABI_OK(m->abi_version)) die("module ABI is not 1.x", nd->path);
    if (m->struct_size < TS_MODULE_BASE_BYTES)
        die("module vtable is too small", nd->path);
    if (m->num_params > TS_MAX_PARAMS)
        die("module declares too many params", nd->path);
    if (!m->params) die("module has no parameter table", nd->path);
    if (m->instance_size == 0u || m->instance_size > TS_MAX_INSTANCE_BYTES)
        die("module instance does not fit", nd->path);
    if (!m->init || !m->set_param || !m->get_param)
        die("module vtable is incomplete", nd->path);

    if (TS_MODULE_HAS_RENDER_FX(m)) {
        if (m->in_channels > TS_MAX_CHANNELS ||
            m->out_channels == 0u || m->out_channels > TS_MAX_CHANNELS)
            die("module declares too many channels", nd->path);
        nd->in_ch = m->in_channels;
        nd->out_ch = m->out_channels;
    } else {
        /* The pre-port vtable: a synth module with a mono render(). */
        if (!m->render)
            die("module has neither render() nor render_fx()", nd->path);
        nd->in_ch = 0u;
        nd->out_ch = 1u;
    }
    nd->m = m;
}

int main(int argc, char **argv) {
    static ts_node_t nodes[TS_MAX_CHAIN];
    int n_nodes = 0;
    const char *out = 0;
    int note = 60, vel = 100, sr = 48000, block = 64, list = 0;
    double seconds = 1.0;
    char tmp[4096];
    FILE *wav = 0;
    uint32_t total, done, n;
    uint64_t sumsq = 0;
    int32_t peak = 0;
    int k, i;

    memset(nodes, 0, sizeof nodes);
    if (argc < 2) { usage(argv[0]); return 2; }

    for (k = 1; k < argc; k++) {
        const char *a = argv[k];

        if (!strcmp(a, "--list")) {
            list = 1;
        } else if (!strcmp(a, "--out") && k + 1 < argc) {
            out = argv[++k];
        } else if (!strcmp(a, "--note") && k + 1 < argc) {
            note = atoi(argv[++k]);
        } else if (!strcmp(a, "--vel") && k + 1 < argc) {
            vel = atoi(argv[++k]);
        } else if (!strcmp(a, "--seconds") && k + 1 < argc) {
            seconds = atof(argv[++k]);
        } else if (!strcmp(a, "--sr") && k + 1 < argc) {
            sr = atoi(argv[++k]);
        } else if (!strcmp(a, "--block") && k + 1 < argc) {
            block = atoi(argv[++k]);
        } else if (!strcmp(a, "--param") && k + 1 < argc) {
            const char *p = argv[++k];
            const char *eq = strchr(p, '=');
            const char *colon;
            int node = 0, id;

            if (!eq) die("--param wants [node:]id=value", p);
            colon = (const char *)memchr(p, ':', (size_t)(eq - p));
            if (colon) {
                node = atoi(p);
                id = atoi(colon + 1);
            } else {
                id = atoi(p);
            }
            if (node < 0 || node >= (int)TS_MAX_CHAIN)
                die("bad node in --param", p);
            if (id < 0 || id >= (int)TS_MAX_PARAMS)
                die("bad parameter id", p);
            nodes[node].override_value[id] = atoi(eq + 1);
            nodes[node].have_override[id] = 1;
        } else if (a[0] == '-' && a[1] == '-') {
            usage(argv[0]);
            return 2;
        } else {
            if (n_nodes >= (int)TS_MAX_CHAIN)
                die("too many modules in the chain", 0);
            nodes[n_nodes].path = a;
            n_nodes++;
        }
    }
    if (n_nodes == 0) { usage(argv[0]); return 2; }
    for (k = n_nodes; k < (int)TS_MAX_CHAIN; k++)
        for (i = 0; i < (int)TS_MAX_PARAMS; i++)
            if (nodes[k].have_override[i])
                die("--param names a module that is not in the chain", 0);

    if (note < 0) note = 0;
    if (note > 127) note = 127;
    if (vel < 0) vel = 0;
    if (vel > 127) vel = 127;
    if (sr < 8000) sr = 8000;
    if (sr > 192000) sr = 192000;
    if (seconds < 0.0) seconds = 0.0;
    if (seconds > 600.0) seconds = 600.0;

    for (k = 0; k < n_nodes; k++) load_node(&nodes[k]);

    if (list) {
        for (k = 0; k < n_nodes; k++) {
            const ts_module_t *m = nodes[k].m;
            printf("%s [%s]: %u params, %u voices, %u in / %u out, "
                   "%u-byte instance\n",
                   m->name ? m->name : "?",
                   TS_MODULE_IS_EFFECT(m) ? "effect" : "synth",
                   (unsigned)m->num_params, (unsigned)m->max_voices,
                   (unsigned)nodes[k].in_ch, (unsigned)nodes[k].out_ch,
                   (unsigned)m->instance_size);
            for (i = 0; i < (int)m->num_params; i++)
                printf("  %d  %-8s  %d..%d  init %d  type %u\n",
                       i, m->params[i].name, m->params[i].min,
                       m->params[i].max, m->params[i].init,
                       (unsigned)m->params[i].type);
        }
        for (k = 0; k < n_nodes; k++) dlclose(nodes[k].handle);
        return 0;
    }

    if (block < 1) block = 1;
    if (block > (int)TS_MAX_FRAMES) block = (int)TS_MAX_FRAMES;
    for (k = 0; k < n_nodes; k++)
        if (nodes[k].m->max_frames && block > (int)nodes[k].m->max_frames)
            block = (int)nodes[k].m->max_frames;

    for (k = 0; k < n_nodes; k++) {
        ts_node_t *nd = &nodes[k];
        ts_desc_t desc;
        uint8_t p;

        nd->inst = calloc(1, TS_MAX_INSTANCE_BYTES);
        if (!nd->inst) die("out of memory", 0);

        desc.samplerate = (uint32_t)sr;
        desc.max_frames = (uint16_t)block;
        desc.input_channels = nd->in_ch;
        desc.output_channels = nd->out_ch;
        if (nd->m->init(nd->inst, &desc) != 0)
            die("module init failed", nd->path);

        /* Scratch comes after init(). init() may zero the instance, so the
         * module clears the buffer in set_scratch() if it needs to. */
        if (TS_MODULE_HAS_SCRATCH(nd->m) && nd->m->fx_scratch_bytes > 0u) {
            size_t bytes = (size_t)nd->m->fx_scratch_bytes;

            nd->scratch = calloc(1, bytes);
            if (!nd->scratch) die("cannot allocate module scratch", nd->path);
            nd->m->set_scratch(nd->inst, nd->scratch,
                               (uint32_t)bytes);
        }

        for (p = 0; p < nd->m->num_params; p++)
            nd->m->set_param(nd->inst, p, nd->m->params[p].init);
        for (p = 0; p < nd->m->num_params; p++)
            if (nd->have_override[p])
                nd->m->set_param(nd->inst, p, nd->override_value[p]);
        for (p = nd->m->num_params; p < TS_MAX_PARAMS; p++)
            if (nd->have_override[p])
                die("--param names a parameter this module does not have",
                    nd->path);

        fprintf(stderr, "tshost: %s (%s module, %u in, %u out)\n",
                nd->m->name ? nd->m->name : "?",
                TS_MODULE_IS_EFFECT(nd->m) ? "effect" : "synth",
                (unsigned)nd->in_ch, (unsigned)nd->out_ch);
    }

    total = (uint32_t)(seconds * (double)sr);
    if (total == 0u) total = 1u;

    if (out) {
        if (snprintf(tmp, sizeof(tmp), "%s.tmp", out) >= (int)sizeof(tmp))
            die("output path is too long", out);
        wav = fopen(tmp, "wb");
        if (!wav) die("cannot create", tmp);
        wav_header(wav, total, (uint32_t)sr);
    }

    /* Notes go to the first node with note_on(). Normally the synth module
     * at the head. Effect modules have no note callback. */
    for (k = 0; k < n_nodes; k++) {
        if (nodes[k].m->note_on) {
            nodes[k].m->note_on(nodes[k].inst, (uint8_t)note, (uint8_t)vel);
            break;
        }
    }

    for (done = 0; done < total; ) {
        n = total - done;
        if (n > (uint32_t)block) n = (uint32_t)block;

        for (k = 0; k < n_nodes; k++) {
            ts_node_t *nd = &nodes[k];

            if (k == 0) {
                if (nd->in_ch)
                    memset(nd->in, 0,
                           (size_t)n * nd->in_ch * sizeof(ts_q15_t));
            } else {
                feed(&nodes[k - 1], nd, n);
            }
            if (TS_MODULE_HAS_RENDER_FX(nd->m))
                nd->m->render_fx(nd->inst, nd->in, nd->out, n);
            else
                nd->m->render(nd->inst, nd->out, n);
        }

        {
            const ts_node_t *last = &nodes[n_nodes - 1];
            uint8_t ch = last->out_ch;
            uint32_t f;

            for (f = 0; f < n; f++) {
                int32_t l = last->out[f * ch];
                int32_t r = ch > 1u ? last->out[f * ch + 1u] : l;
                int32_t a;

                a = l < 0 ? -l : l;
                if (a > peak) peak = a;
                a = r < 0 ? -r : r;
                if (a > peak) peak = a;
                sumsq += (uint64_t)((int64_t)l * l) +
                         (uint64_t)((int64_t)r * r);
                if (wav) {
                    put_u16(wav, (uint16_t)(int16_t)l);
                    put_u16(wav, (uint16_t)(int16_t)r);
                }
            }
        }
        done += n;
    }

    if (wav) {
        if (fclose(wav) != 0) die("write failed", tmp);
        if (rename(tmp, out) != 0) die("cannot replace", out);
    }
    printf("frames=%u peak=%d rms=%.3f\n", (unsigned)total, (int)peak,
           sqrt((double)sumsq / (double)(total * 2u)));

    for (k = 0; k < n_nodes; k++) {
        free(nodes[k].scratch);
        free(nodes[k].inst);
        dlclose(nodes[k].handle);
    }
    return 0;
}
