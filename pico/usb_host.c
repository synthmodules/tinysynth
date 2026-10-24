/* PIO-USB MIDI host on core 1, for a keyboard on the PIO-USB port. */

#include <stdint.h>

#include "pico/multicore.h"
#include "pico/time.h"
#include "tusb.h"

#include "pio_usb.h"

#include "host.h"

/* Read over SWD: did a keyboard enumerate, and how many bytes arrived. */
volatile uint32_t ts_host_mounted;
volatile uint32_t ts_host_rx_bytes;

static void host_core(void) {
    sleep_ms(10);

    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    /* I2S owns PIO 0. The host uses PIO 1 for both directions and DMA 1, so
     * it works on the RP2040's two PIO blocks as well as on the RP2350. */
    cfg.pio_tx_num = 1;
    cfg.pio_rx_num = 1;
    cfg.tx_ch = 1;

    tuh_configure(1, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
    tuh_init(1);

    while (true) tuh_task();
}

void usb_host_init(void) {
    multicore_launch_core1(host_core);
}

void tuh_midi_mount_cb(uint8_t idx, const tuh_midi_mount_cb_t *data) {
    (void)idx;
    (void)data;
    ts_host_mounted = 1;
}

void tuh_midi_umount_cb(uint8_t idx) {
    (void)idx;
    ts_host_mounted = 0;
}

void tuh_midi_rx_cb(uint8_t idx, uint32_t xferred_bytes) {
    (void)xferred_bytes;
    uint8_t cable;
    uint8_t buf[64];

    while (tuh_midi_read_available(idx) > 0) {
        const uint32_t n = tuh_midi_stream_read(idx, &cable, buf, sizeof(buf));
        if (n == 0) break;
        ts_host_rx_bytes += n;
        pico_midi_host_push(buf, n);
    }
}
