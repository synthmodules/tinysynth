#ifndef TS_PICO_HOST_H
#define TS_PICO_HOST_H

#include <stddef.h>
#include <stdint.h>

#include "tinysynth.h"

/* The loaded module and its instance, shared by the MIDI parser. */
extern const ts_module_t *g_module;
extern void *g_instance;

void usb_midi_init(void);
void usb_midi_task(void);
void pico_midi_host_push(const uint8_t *data, size_t len);

void usb_host_init(void);

#endif
