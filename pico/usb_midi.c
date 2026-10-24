/* Notes, CC and NRPN from the native USB MIDI device and the PIO-USB host. */

#include "usb_midi.h"

#include <stdbool.h>
#include <stdint.h>

#include "pico/util/queue.h"
#include "tusb.h"

#include "host.h"

enum { CC_BASE = 21 };

typedef struct {
    uint8_t status;
    uint8_t data[2];
    uint8_t ndata;
    uint8_t want;
} parser_t;

static parser_t g_usb;
static parser_t g_host;
static queue_t g_host_q;

static struct {
    uint8_t msb;
    uint8_t lsb;
    bool have_addr;
    bool have_lsb;
    uint8_t data_lsb;
} g_nrpn;

static void set_param(uint8_t id, int32_t value, int32_t value_max) {
    if (!g_module || !g_instance || id >= g_module->num_params) return;

    const ts_param_t *p = &g_module->params[id];
    const int32_t span = (int32_t)p->max - (int32_t)p->min;
    const int32_t v = p->min +
        (span <= 0 ? 0 : (int32_t)(((int64_t)value * span + value_max / 2) /
                                   value_max));
    if (g_module->set_param) g_module->set_param(g_instance, id, v);
}

static void all_notes_off(void) {
    if (g_module && g_instance && g_module->all_notes_off)
        g_module->all_notes_off(g_instance);
}

static void control_change(uint8_t cc, uint8_t value) {
    switch (cc) {
    case 99:
        g_nrpn.msb = value;
        g_nrpn.have_addr = true;
        g_nrpn.have_lsb = false;
        return;
    case 98:
        g_nrpn.lsb = value;
        g_nrpn.have_addr = true;
        g_nrpn.have_lsb = false;
        return;
    case 38:
        g_nrpn.data_lsb = value;
        g_nrpn.have_lsb = true;
        return;
    case 6: {
        if (!g_nrpn.have_addr) return;
        const int v = g_nrpn.have_lsb
                          ? ((value & 0x7F) << 7) | g_nrpn.data_lsb
                          : (value & 0x7F);
        const int vmax = g_nrpn.have_lsb ? 16383 : 127;
        g_nrpn.have_lsb = false;
        if (g_nrpn.msb == 0) set_param(g_nrpn.lsb, v, vmax);
        return;
    }
    case 120:
    case 123:
        all_notes_off();
        return;
    default:
        break;
    }

    if (cc >= CC_BASE && cc < CC_BASE + TS_MAX_PARAMS) {
        set_param((uint8_t)(cc - CC_BASE), value, 127);
    }
}

static void handle_message(uint8_t status, const uint8_t *data) {
    if (!g_module || !g_instance) return;

    switch (status & 0xF0) {
    case 0x80:
        if (g_module->note_off) g_module->note_off(g_instance, data[0]);
        break;
    case 0x90:
        if (data[1] == 0) {
            if (g_module->note_off) g_module->note_off(g_instance, data[0]);
        } else if (g_module->note_on) {
            g_module->note_on(g_instance, data[0], data[1]);
        }
        break;
    case 0xB0:
        control_change(data[0], data[1]);
        break;
    case 0xD0:
        if (g_module->channel_pressure)
            g_module->channel_pressure(g_instance, data[0]);
        break;
    case 0xE0:
        if (g_module->pitch_bend) {
            g_module->pitch_bend(g_instance,
                                 (uint16_t)(((uint16_t)data[1] << 7) | data[0]));
        }
        break;
    default:
        break;
    }
}

static void parse_byte(parser_t *p, uint8_t b) {
    if (b >= 0xF8) return;
    if (b >= 0xF0) {
        p->status = 0;
        p->ndata = 0;
        return;
    }
    if (b & 0x80) {
        p->status = b;
        p->ndata = 0;
        const uint8_t type = b & 0xF0;
        p->want = (type == 0xC0 || type == 0xD0) ? 1 : 2;
        return;
    }
    if (p->status == 0 || p->ndata >= p->want) return;
    p->data[p->ndata++] = b;
    if (p->ndata == p->want) {
        handle_message(p->status, p->data);
        p->ndata = 0;
    }
}

void usb_midi_init(void) {
    queue_init(&g_host_q, sizeof(uint8_t), 256);
    /* The device stack is on core 0; the host stack is tuh_init(1) on core 1. */
    tud_init(0);
}

void pico_midi_host_push(const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        (void)queue_try_add(&g_host_q, &data[i]);
    }
}

void usb_midi_task(void) {
    tud_task();

    uint8_t buf[64];
    uint32_t budget = 512;
    while (budget && tud_midi_available()) {
        const uint32_t want = budget < sizeof(buf) ? budget : sizeof(buf);
        const uint32_t n = tud_midi_stream_read(buf, want);
        if (n == 0) break;
        for (uint32_t i = 0; i < n; i++) parse_byte(&g_usb, buf[i]);
        budget -= n;
    }

    uint8_t b;
    uint32_t host_budget = 256;
    while (host_budget-- && queue_try_remove(&g_host_q, &b)) {
        parse_byte(&g_host, b);
    }
}
