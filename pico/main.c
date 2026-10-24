/* Audio, DAC and USB MIDI for a tinysynth module on a Pico board. */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pico/audio.h"
#include "pico/audio_i2s.h"
#include "pico/stdlib.h"

#include "host.h"
#include "pcm5122.h"
#include "ts_elf_pico.h"

#define FRAMES 256u

extern const unsigned char ts_module_image[];
extern const size_t ts_module_image_len;

const ts_module_t *g_module;
void *g_instance;

static uint8_t g_instance_mem[TS_MAX_INSTANCE_BYTES] __attribute__((aligned(8)));
static ts_elf_t *g_image;

static int load_module(void) {
    const ts_module_t *(*get)(void);
    const ts_module_t *m;

    g_image = ts_elf_pico_load(ts_module_image, ts_module_image_len);
    if (!g_image) {
        printf("load: %s\n", ts_elf_error());
        return 0;
    }

    get = (const ts_module_t *(*)(void))ts_elf_sym(g_image, "ts_module");
    if (!get) {
        printf("load: no ts_module symbol\n");
        return 0;
    }
    m = get();
    if (!m || !TS_ABI_OK(m->abi_version) || !m->init || !m->render) {
        printf("load: incompatible module\n");
        return 0;
    }
    if (m->instance_size > sizeof(g_instance_mem)) {
        printf("load: instance too large\n");
        return 0;
    }

    ts_desc_t d = {
        .samplerate = 48000,
        .max_frames = FRAMES,
        .input_channels = 0,
        .output_channels = 2,
    };
    if (m->init(g_instance_mem, &d) != 0) {
        printf("load: init failed\n");
        return 0;
    }
    for (uint8_t i = 0; i < m->num_params; i++) {
        if (m->set_param) m->set_param(g_instance_mem, i, m->params[i].init);
    }

    g_module = m;
    g_instance = g_instance_mem;
    printf("module: %s, %u params, %u voices\n", m->name ? m->name : "?",
           (unsigned)m->num_params, (unsigned)m->max_voices);
    return 1;
}

int main(void) {
    stdio_init_all();

    if (!load_module()) {
        /* Keep the USB device and the DAC alive for inspection rather than
         * resetting in a loop; the render path is silent. */
        g_module = NULL;
        g_instance = NULL;
    }

    static audio_format_t fmt = {
        .sample_freq = 48000,
        .format = AUDIO_BUFFER_FORMAT_PCM_S16,
        .channel_count = 2,
    };
    static audio_buffer_format_t buf_fmt = {
        .format = &fmt,
        .sample_stride = 4,
    };

    audio_buffer_pool_t *pool =
        audio_new_producer_pool(&buf_fmt, 3, FRAMES);
    if (!pool) return 1;

    audio_i2s_config_t cfg = {
        .data_pin = 21,
        .clock_pin_base = 18,
        .dma_channel = 0,
        .pio_sm = 0,
    };
    (void)audio_i2s_setup(&fmt, &cfg);

    /* The DAC must be configured before BCLK starts. */
    (void)pcm5122_init();

    if (!audio_i2s_connect(pool)) return 1;
    audio_i2s_set_enabled(true);

    usb_midi_init();
    usb_host_init();

    static ts_q15_t mono[FRAMES];

    while (true) {
        usb_midi_task();

        audio_buffer_t *ab = take_audio_buffer(pool, true);
        if (!ab) continue;

        const uint32_t frames = ab->max_sample_count;
        int16_t *dst = (int16_t *)ab->buffer->bytes;

        for (uint32_t done = 0; done < frames;) {
            uint32_t n = frames - done;
            if (n > FRAMES) n = FRAMES;

            if (g_module) {
                g_module->render(g_instance, mono, n);
            } else {
                memset(mono, 0, n * sizeof(mono[0]));
            }
            for (uint32_t i = 0; i < n; i++) {
                dst[(done + i) * 2u] = mono[i];
                dst[(done + i) * 2u + 1u] = mono[i];
            }
            done += n;
        }

        ab->sample_count = frames;
        give_audio_buffer(pool, ab);
    }
}
