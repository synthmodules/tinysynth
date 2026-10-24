# TSPico

One codebase for the RP2040 and the RP2350. The board selects the platform;
the same `-pico.synthmodule` loads on both.

## Build the module

From the tinysynth root:

```sh
make pico MODULE=tiny
```

This writes `build/tiny/pico/tiny-pico.synthmodule`, built for Cortex-M0+
(ARMv6-M, soft float). It has no imports and only R_ARM_RELATIVE
relocations.

## Build the host

A board and a module are chosen independently. The module is whatever
`TS_MODULE_FILE` names, so the same host source embeds a different module per
build:

```sh
bash pico/build.sh rp2040 tiny
bash pico/build.sh rp2350 drums
```

or by hand:

```sh
cmake -S pico -B pico/build-rp2350-drums -G Ninja \
    -DPICO_BOARD=waveshare_rp2350_pizero \
    -DTS_MODULE_FILE=$PWD/build/drums/pico/drums-pico.synthmodule
cmake --build pico/build-rp2350-drums
```

Needs `PICO_SDK_PATH`, `PICO_EXTRAS_PATH` and `PICO_PIO_USB_PATH`, and a
TinyUSB with the MIDI host class (0.19 or newer). The outputs are
`tspico.elf` and `tspico.uf2` in each build directory.

## At runtime

- The module is embedded in flash and loaded at boot with the same in-memory
  ELF loader the Tracker host uses.
- PCM5122 Audio Board (A) on I2C1 GP2/GP3, I2S on GP18/GP19/GP21.
- Native USB-C is a MIDI device for notes, CC 21..29 and NRPN.
- The PIO-USB port (GP28/GP29) is a MIDI host for a keyboard. It uses PIO1
  and DMA1; I2S keeps PIO0 and DMA0.
- There is no upload path yet; the module comes from the firmware.
