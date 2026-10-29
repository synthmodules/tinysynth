/*
 * tshost_wasm.c - offline host for a portable module.
 *
 * Same command line as tshost.c, but the module is a wasm32 file with no
 * imports, run by an embedded WAMR interpreter.  This is the "one file, any
 * host" side of the design; the native .synthmodule remains the fast path.
 * The portable build is named <name>-wasm.synthmodule; this host takes it by
 * path, so it does not care what it is called.
 *
 * Build (WAMR headers and a vmlib built for the host):
 *   make wasmhost WAMR_DIR=/path/to/wasm-micro-runtime \
 *                 WAMR_LIB=/path/to/libvmlib.a
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wasm_export.h"

#include "tinysynth.h"
#include "ts_wasm.h"

#define TS_WASM_STRING_MAX 64

typedef struct {
    ts_wasm_info_t info;
    char           name[TS_WASM_STRING_MAX];
    struct {
        ts_wasm_param_t p;
        char            name[TS_WASM_STRING_MAX];
    } param[TS_MAX_PARAMS];
    uint32_t audio_off;
} ts_wasm_desc_host_t;

typedef struct {
    wasm_module_t      module;
    wasm_module_inst_t inst;
    wasm_exec_env_t    env;
    uint8_t           *image;
    ts_wasm_desc_host_t desc;
    wasm_function_inst_t info_ptr;
    wasm_function_inst_t init;
    wasm_function_inst_t render;
    wasm_function_inst_t set_param;
    wasm_function_inst_t get_param;
    wasm_function_inst_t note_on;
    wasm_function_inst_t param_str;
} ts_wasm_host_t;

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
        "usage: %s <module-wasm.synthmodule> [options]\n"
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
    fprintf(stderr, "tshost_wasm: %s%s%s\n", msg, arg ? ": " : "",
            arg ? arg : "");
    exit(1);
}

static void die_wasm(ts_wasm_host_t *h, const char *msg) {
    const char *e = h->inst ? wasm_runtime_get_exception(h->inst) : NULL;
    fprintf(stderr, "tshost_wasm: %s%s%s\n", msg, e ? ": " : "", e ? e : "");
    exit(1);
}

static uint32_t call0(ts_wasm_host_t *h, wasm_function_inst_t fn) {
    uint32_t argv[1] = {0};
    if (!wasm_runtime_call_wasm(h->env, fn, 0, argv)) die_wasm(h, "call failed");
    return argv[0];
}

static uint32_t call2(ts_wasm_host_t *h, wasm_function_inst_t fn,
                      uint32_t a, uint32_t b) {
    uint32_t argv[2] = {a, b};
    if (!wasm_runtime_call_wasm(h->env, fn, 2, argv)) die_wasm(h, "call failed");
    return argv[0];
}

static void call2v(ts_wasm_host_t *h, wasm_function_inst_t fn,
                   uint32_t a, uint32_t b) {
    uint32_t argv[2] = {a, b};
    if (!wasm_runtime_call_wasm(h->env, fn, 2, argv)) die_wasm(h, "call failed");
}

static wasm_function_inst_t lookup(ts_wasm_host_t *h, const char *name) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(h->inst, name);
    if (!fn) die("module does not export", name);
    return fn;
}

static void *app_ptr(ts_wasm_host_t *h, uint32_t off, uint32_t len) {
    void *p;
    if (off == 0u || len == 0u) return NULL;
    if (!wasm_runtime_validate_app_addr(h->inst, off, len)) return NULL;
    p = wasm_runtime_addr_app_to_native(h->inst, off);
    return p;
}

/* Copy a NUL-terminated string out of linear memory, validating each byte
 * instead of trusting the module's length. */
static int app_string(ts_wasm_host_t *h, uint32_t off, char *out, size_t size) {
    size_t i;

    if (size == 0u) return -1;
    for (i = 0; i + 1u < size; i++) {
        const char *p = (const char *)app_ptr(h, off + (uint32_t)i, 1u);
        if (!p) return -1;
        out[i] = *p;
        if (out[i] == '\0') return 0;
    }
    out[size - 1u] = '\0';
    return 0;
}

static int read_file(const char *path, uint8_t **buf, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    long n;

    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    n = ftell(f);
    if (n <= 0) { fclose(f); return -1; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
    *buf = (uint8_t *)malloc((size_t)n);
    if (!*buf) { fclose(f); return -1; }
    if (fread(*buf, 1, (size_t)n, f) != (size_t)n) {
        free(*buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    *size = (uint32_t)n;
    return 0;
}

static void host_open(ts_wasm_host_t *h, const char *path) {
    RuntimeInitArgs args;
    char err[128];
    uint32_t info_off, i, n;

    memset(h, 0, sizeof(*h));
    if (read_file(path, &h->image, &n) != 0) die("cannot read", path);

    memset(&args, 0, sizeof(args));
    args.mem_alloc_type = Alloc_With_System_Allocator;
    if (!wasm_runtime_full_init(&args)) die("WAMR init failed", NULL);
    h->module = wasm_runtime_load(h->image, n, err, sizeof(err));
    if (!h->module) die("load failed", err);
    h->inst = wasm_runtime_instantiate(h->module, 64u * 1024u, 0u,
                                       err, sizeof(err));
    if (!h->inst) die("instantiate failed", err);
    h->env = wasm_runtime_create_exec_env(h->inst, 64u * 1024u);
    if (!h->env) die("exec env failed", NULL);

    h->info_ptr = lookup(h, "ts_wasm_info_ptr");
    h->init = lookup(h, "ts_wasm_init");
    h->render = lookup(h, "ts_wasm_render");
    h->set_param = lookup(h, "ts_wasm_set_param");
    h->get_param = lookup(h, "ts_wasm_get_param");
    h->note_on = lookup(h, "ts_wasm_note_on");
    h->param_str = lookup(h, "ts_wasm_param_str");

    info_off = call0(h, h->info_ptr);
    if (!app_ptr(h, info_off, (uint32_t)sizeof(ts_wasm_info_t)))
        die("module has no readable descriptor", NULL);
    memcpy(&h->desc.info, app_ptr(h, info_off, (uint32_t)sizeof(ts_wasm_info_t)),
           sizeof(ts_wasm_info_t));
    if (h->desc.info.magic != TS_WASM_MAGIC)
        die("not a tinysynth wasm module", NULL);
    if (h->desc.info.abi_version != TS_WASM_ABI_VERSION)
        die("wasm ABI is not 1.x", NULL);
    if (h->desc.info.struct_size < (uint32_t)sizeof(ts_wasm_info_t))
        die("wasm descriptor is too small", NULL);
    if (h->desc.info.num_params > TS_MAX_PARAMS)
        die("module declares too many params", NULL);
    if (h->desc.info.audio_frames == 0u)
        die("module has no audio buffer", NULL);
    if (app_string(h, h->desc.info.name, h->desc.name,
                   sizeof(h->desc.name)) != 0)
        die("module name is outside linear memory", NULL);
    if (!app_ptr(h, h->desc.info.params,
                 h->desc.info.num_params * (uint32_t)sizeof(ts_wasm_param_t)))
        die("parameter table is outside linear memory", NULL);
    if (!app_ptr(h, h->desc.info.audio,
                 h->desc.info.audio_frames * (uint32_t)sizeof(ts_q15_t)))
        die("audio buffer is outside linear memory", NULL);
    h->desc.audio_off = h->desc.info.audio;

    for (i = 0; i < h->desc.info.num_params; i++) {
        uint32_t off = h->desc.info.params +
                       i * (uint32_t)sizeof(ts_wasm_param_t);
        const ts_wasm_param_t *p =
            (const ts_wasm_param_t *)app_ptr(h, off,
                                             (uint32_t)sizeof(*p));
        memcpy(&h->desc.param[i].p, p, sizeof(*p));
        if (app_string(h, h->desc.param[i].p.name, h->desc.param[i].name,
                       sizeof(h->desc.param[i].name)) != 0)
            die("parameter name is outside linear memory", NULL);
    }
}

static int host_init(ts_wasm_host_t *h, uint32_t sr, uint32_t frames) {
    return (int32_t)call2(h, h->init, sr, frames);
}

static void host_close(ts_wasm_host_t *h) {
    if (h->env) wasm_runtime_destroy_exec_env(h->env);
    if (h->inst) wasm_runtime_deinstantiate(h->inst);
    if (h->module) wasm_runtime_unload(h->module);
    wasm_runtime_destroy();
    free(h->image);
}

int main(int argc, char **argv) {
    ts_wasm_host_t h;
    const char *path, *out = 0;
    int note = 60, vel = 100, sr = 48000, block = 64, list = 0;
    double seconds = 1.0;
    int32_t override_value[TS_MAX_PARAMS];
    uint8_t have_override[TS_MAX_PARAMS];
    char tmp[4096];
    FILE *wav = 0;
    ts_q15_t *audio;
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

    host_open(&h, path);

    if (list) {
        printf("%s: %u params, %u voices, %u-byte instance\n", h.desc.name,
               (unsigned)h.desc.info.num_params,
               (unsigned)h.desc.info.max_voices,
               (unsigned)h.desc.info.instance_size);
        for (i = 0; i < h.desc.info.num_params; i++) {
            const ts_wasm_param_t *p = &h.desc.param[i].p;
            printf("  %u  %-8s  %d..%d  init %d  type %u\n", (unsigned)i,
                   h.desc.param[i].name, (int)p->min, (int)p->max,
                   (int)p->init, (unsigned)p->type);
        }
        host_close(&h);
        return 0;
    }

    if (block < 1) block = 1;
    if (block > (int)TS_MAX_FRAMES) block = TS_MAX_FRAMES;
    if ((uint32_t)block > h.desc.info.max_frames)
        block = (int)h.desc.info.max_frames;
    if (host_init(&h, (uint32_t)sr, (uint32_t)block) != 0)
        die("module init failed", NULL);

    for (i = 0; i < h.desc.info.num_params; i++)
        if (have_override[i])
            call2v(&h, h.set_param, i, (uint32_t)override_value[i]);

    total = (uint32_t)(seconds * (double)sr);
    if (total == 0u) total = 1u;

    if (out) {
        if (snprintf(tmp, sizeof(tmp), "%s.tmp", out) >= (int)sizeof(tmp))
            die("output path is too long", out);
        wav = fopen(tmp, "wb");
        if (!wav) die("cannot create", tmp);
        wav_header(wav, total, (uint32_t)sr);
    }

    audio = (ts_q15_t *)app_ptr(&h, h.desc.audio_off,
                                h.desc.info.audio_frames *
                                    (uint32_t)sizeof(ts_q15_t));
    if (!audio) die("audio buffer is outside linear memory", NULL);

    call2v(&h, h.note_on, (uint32_t)note, (uint32_t)vel);
    for (done = 0; done < total; ) {
        uint32_t n = total - done;
        if (n > (uint32_t)block) n = (uint32_t)block;
        if (!wasm_runtime_call_wasm(h.env, h.render, 1, &n))
            die_wasm(&h, "render failed");
        for (i = 0; i < n; i++) {
            int32_t s = audio[i];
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

    host_close(&h);
    return 0;
}
