#ifndef TS_PICO_USB_MIDI_H
#define TS_PICO_USB_MIDI_H

#include <stddef.h>
#include <stdint.h>

void usb_midi_init(void);
void usb_midi_task(void);
void pico_midi_host_push(const uint8_t *data, size_t len);

#endif
