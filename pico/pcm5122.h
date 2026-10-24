#ifndef TSPICO_PCM5122_H
#define TSPICO_PCM5122_H

#include <stdbool.h>

/* Initialise the Waveshare PCM5122 Audio Board (A) on I2C1 (GP2 SDA / GP3 SCL,
 * address 0x4C). Call BEFORE the I2S BCLK starts: the board has no MCLK and
 * uses BCLK as its PLL reference, but while BCLK runs the DAC clock-stretches
 * I2C until its PLL locks, which hangs the bus. Returns false if it NACKs. */
bool pcm5122_init(void);

#endif
