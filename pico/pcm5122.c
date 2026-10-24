/*
 * PCM5122 init for the Waveshare Audio Board (A).
 *
 * The board is an I2S slave with no MCLK and no audio oscillator; it derives
 * its clock from BCLK. Configure it BEFORE the I2S BCLK starts: while BCLK
 * runs the DAC clock-stretches I2C until its PLL locks.
 *
 * The register values are the TI datasheet's page-0 settings.
 */
#include "pcm5122.h"

#include <stdint.h>

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

#define PCM5122_ADDR 0x4C
#define PCM5122_I2C  i2c1
#define PCM5122_SDA  2
#define PCM5122_SCL  3

static bool wr(uint8_t reg, uint8_t val) {
    const uint8_t buf[2] = { reg, val };
    /* Timed, not blocking: a DAC holding SDA/SCL low while its PLL is not
     * locked must not hang the firmware with no visible reason. */
    return i2c_write_timeout_us(PCM5122_I2C, PCM5122_ADDR, buf, 2, false,
                                5000) == 2;
}

/* Nine clocks with SDA released, then a STOP. A slave that was reset in the
 * middle of a transfer can hold SDA low; without this every write blocks. */
static void bus_recover(void) {
    gpio_init(PCM5122_SDA);
    gpio_set_dir(PCM5122_SDA, GPIO_IN);
    gpio_pull_up(PCM5122_SDA);

    gpio_init(PCM5122_SCL);
    gpio_set_dir(PCM5122_SCL, GPIO_OUT);
    gpio_put(PCM5122_SCL, 1);

    for (int i = 0; i < 9; ++i) {
        gpio_put(PCM5122_SCL, 0);
        sleep_us(5);
        gpio_put(PCM5122_SCL, 1);
        sleep_us(5);
    }

    gpio_set_dir(PCM5122_SDA, GPIO_OUT);
    gpio_put(PCM5122_SDA, 0);
    sleep_us(5);
    gpio_put(PCM5122_SCL, 1);
    sleep_us(5);
    gpio_put(PCM5122_SDA, 1);
    sleep_us(5);
}

bool pcm5122_init(void) {
    bus_recover();
    i2c_init(PCM5122_I2C, 100000);
    gpio_set_function(PCM5122_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PCM5122_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PCM5122_SDA);
    gpio_pull_up(PCM5122_SCL);
    sleep_ms(5);

    /* Page 0, then the datasheet's full reset. The first write is also the
     * presence check: a missing HAT NACKs and we return false. */
    if (!wr(0x00, 0x00)) return false;
    if (!wr(0x01, 0x11)) return false;
    sleep_ms(100);

    if (!wr(0x0D, 0x10)) return false;  /* PLL reference = BCK (no SCK) */
    if (!wr(0x25, 0x08)) return false;  /* ignore SCK errors */
    if (!wr(0x28, 0x00)) return false;  /* I2S, 16-bit */
    if (!wr(0x02, 0x00)) return false;  /* power up */
    if (!wr(0x03, 0x00)) return false;  /* unmute */
    if (!wr(0x3D, 0x30)) return false;  /* digital volume L, 0 dB */
    if (!wr(0x3E, 0x30)) return false;  /* digital volume R, 0 dB */
    return true;
}


