/*
 * tshost.c - offline host for a .synthmodule.
 *
 * Loads the module with dlopen, pushes every declared default, plays one note
 * and either writes a stereo 16-bit WAV or prints peak/RMS.  This is the
 * "loads like dlsynth" side of the ABI.
 *
 * Build: make host
 * Use:   ./build/tiny/host/tshost build/tiny/host/tiny-x86_64.synthmodule \
 *            --out tiny.wav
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
        "usage: %s <module-arch.synthmodule> [options]\n"
        "  --list              print the module's parameter table\n"
        "  --out <file.wav>    render a stereo 16-bit WAV\n"
        "  --note <0..127>     note to play (default 60)\n"
        "  --vel <0..127>      velocity (default 100)\n"
        "  --seconds <n>       render length (default 1.0)\n"
        "  --sr <n>            sample rate (default 48000)\n"
        "  --block <n>         block size (default 64, max %u)\n"
        "  --param <id=value>  override one parameter\n",
        argv0, TS_MAX_FRAMES);
}

static void die(const char *msg, const char *arg) {
    fprintf(stderr, "tshost: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
    exit(1);
}

int main(int argc, char **argv) {
    const char *path, *out = 0;
    const ts_module_t *m;
    const ts_module_t *(*entry)(void);
    void *handle, *inst;
    ts_desc_t desc;
    int note = 60, vel = 100, sr = 48000, block = 64, list = 0;
    double seconds = 1.0;
    int32_t override_value[TS_MAX_PARAMS];
    uint8_t have_override[TS_MAX_PARAMS];
    char tmp[4096];
    FILE *wav = 0;
    ts_q15_t *mono;
    uint32_t total, done, i;
    uint64_t sumsq = 0;
    int32_t peak = 0;

    if (argc < 2) { usage(argv[0]); return 2; }
    path = argv[1];
    memset(have_override, 0, sizeof(have_override));

    for (i = 2; i < (uint32_t)argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--list")) {
            list = 1;
        } else if (!strcmp(a, "--out") && i + 1u < (uint32_t)argc) {
            out = argv[++i];
        } else if (!strcmp(a, "--note") && i + 1u < (uint32_t)argc) {
            note = atoi(argv[++i]);
        } else if (!strcmp(a, "--vel") && i + 1u < (uint32_t)argc) {
            vel = atoi(argv[++i]);
        } else if (!strcmp(a, "--seconds") && i + 1u < (uint32_t)argc) {
            seconds = atof(argv[++i]);
        } else if (!strcmp(a, "--sr") && i + 1u < (uint32_t)argc) {
            sr = atoi(argv[++i]);
        } else if (!strcmp(a, "--block") && i + 1u < (uint32_t)argc) {
            block = atoi(argv[++i]);
        } else if (!strcmp(a, "--param") && i + 1u < (uint32_t)argc) {
            const char *p = argv[++i];
            const char *eq = strchr(p, '=');
            int id;
            if (!eq) die("--param wants id=value", p);
            id = atoi(p);
            if (id < 0 || id >= (int)TS_MAX_PARAMS) die("bad parameter id", p);
            override_value[id] = atoi(eq + 1);
            have_override[id] = 1;
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (note < 0) note = 0;
    if (note > 127) note = 127;
    if (vel < 0) vel = 0;
    if (vel > 127) vel = 127;
    if (sr < 8000) sr = 8000;
    if (sr > 192000) sr = 192000;
    if (seconds < 0.0) seconds = 0.0;
    if (seconds > 600.0) seconds = 600.0;

    handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!handle) die("dlopen failed", dlerror());
    *(void **)(&entry) = dlsym(handle, "ts_module");
    if (!entry) die("no ts_module symbol", dlerror());
    m = entry();
    if (!m) die("ts_module returned NULL", 0);
    if (!TS_ABI_OK(m->abi_version)) die("module ABI is not 1.x", 0);
    if (m->struct_size < TS_MODULE_BASE_BYTES)
        die("module vtable is too small", 0);
    if (m->num_params > TS_MAX_PARAMS) die("module declares too many params", 0);
    if (!m->params) die("module has no parameter table", 0);
    if (m->instance_size == 0u || m->instance_size > TS_MAX_INSTANCE_BYTES)
        die("module instance does not fit", 0);
    if (!m->init || !m->render || !m->set_param || !m->get_param)
        die("module vtable is incomplete", 0);

    if (list) {
        printf("%s: %u params, %u voices, %u-byte instance\n",
               m->name ? m->name : "?", (unsigned)m->num_params,
               (unsigned)m->max_voices, (unsigned)m->instance_size);
        for (i = 0; i < m->num_params; i++)
            printf("  %u  %-8s  %d..%d  init %d  type %u\n",
                   (unsigned)i, m->params[i].name, m->params[i].min,
                   m->params[i].max, m->params[i].init,
                   (unsigned)m->params[i].type);
        dlclose(handle);
        return 0;
    }

    if (block < 1) block = 1;
    if (block > (int)TS_MAX_FRAMES) block = TS_MAX_FRAMES;
    if (m->max_frames && block > (int)m->max_frames) block = m->max_frames;

    inst = calloc(1, TS_MAX_INSTANCE_BYTES);
    if (!inst) die("out of memory", 0);
    desc.samplerate = (uint32_t)sr;
    desc.max_frames = (uint16_t)block;
    desc.input_channels = 0;
    desc.output_channels = 2;
    if (m->init(inst, &desc) != 0) die("module init failed", 0);

    for (i = 0; i < m->num_params; i++)
        m->set_param(inst, (uint8_t)i, m->params[i].init);
    for (i = 0; i < m->num_params; i++)
        if (have_override[i]) m->set_param(inst, (uint8_t)i, override_value[i]);

    total = (uint32_t)(seconds * (double)sr);
    if (total == 0u) total = 1u;

    if (out) {
        if (snprintf(tmp, sizeof(tmp), "%s.tmp", out) >= (int)sizeof(tmp))
            die("output path is too long", out);
        wav = fopen(tmp, "wb");
        if (!wav) die("cannot create", tmp);
        wav_header(wav, total, (uint32_t)sr);
    }

    mono = (ts_q15_t *)malloc((size_t)block * sizeof(*mono));
    if (!mono) die("out of memory", 0);

    m->note_on(inst, (uint8_t)note, (uint8_t)vel);
    for (done = 0; done < total; ) {
        uint32_t n = total - done;
        if (n > (uint32_t)block) n = (uint32_t)block;
        m->render(inst, mono, n);
        for (i = 0; i < n; i++) {
            int32_t s = mono[i];
            int32_t a = s < 0 ? -s : s;
            if (a > peak) peak = a;
            sumsq += (uint64_t)((int64_t)s * (int64_t)s);
            if (wav) {
                put_u16(wav, (uint16_t)(int16_t)s);
                put_u16(wav, (uint16_t)(int16_t)s);
            }
        }
        done += n;
    }

    if (wav) {
        if (fclose(wav) != 0) die("write failed", tmp);
        if (rename(tmp, out) != 0) die("cannot replace", out);
    }
    printf("frames=%u peak=%d rms=%.3f\n", (unsigned)total, (int)peak,
           sqrt((double)sumsq / (double)total));

    free(mono);
    free(inst);
    dlclose(handle);
    return 0;
}
