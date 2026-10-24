# tinysynth

A small integer synth core with thin platform wrappers.  One `.synthmodule`
can be loaded like `dlsynth` on the desktop, linked into a drumlogue or
microKORG2 unit, or compiled into a bare-metal / DSP build.

- Q15 audio, integer phase, no float in the core.
- No libc, no `malloc`, no globals the host has to find.
- 8 voices, 9 parameters, one oscillator -> low-pass -> drive -> ADSR.
- MIT.

## Files

```
include/tinysynth.h        the loadable ABI (ts_module_t)
src/tinysynth.c            reference synth, exports ts_module()
src/ts_tables.h            generated sine and phase-increment tables
host/tshost.c              dlopen host; renders a WAV or prints peak/RMS
test/ts_test.c             native checks
wrap/logue/                minimal hand-written drumlogue / microKORG2 ABIs
wrap/drumlogue/unit.c      drumlogue synth unit
wrap/microkorg2/unit.c     microKORG2 oscillator-slot unit
wrap/generic/              compile-in adapter for other platforms
```

## Build

Native host and checks:

```sh
make
./build/host/tshost build/host/tiny.synthmodule --list
./build/host/tshost build/host/tiny.synthmodule --out tiny.wav --note 60
```

32-bit armhf (what the drumlogue and microKORG2 load), with
`arm-linux-gnueabihf-gcc` on `PATH`:

```sh
make armhf
make drumlogue
make mk2
```

Use `CROSS_COMPILE=/path/to/bin/` (a directory prefix) or override
`ARMHF_CC`/`A64_CC` for another toolchain.

64-bit arm (Move / Schwung and other ARM hosts):

```sh
make aarch64
```

`build/armhf/tiny.drmlgunit` and `build/armhf/tiny.mk2unit` are ordinary
shared objects with the platform's `unit_header` and `unit_*` callbacks.
Modules are compiled freestanding and linked with `-nostdlib`, so they have
no `DT_NEEDED` and no undefined symbols: verify with `readelf -d` and
`nm -D -u`.  That is what keeps a build independent of the device's glibc
version.  The host programs (`tshost`) are ordinary libc programs and do not
take that path.

## Parameters

| # | Name    | Range | Default | Meaning |
|---|---------|-------|---------|---------|
| 0 | WAVE    | 0..3  | 0       | saw, square, triangle, sine |
| 1 | CUTOFF  | 0..127| 96      | 40 Hz .. 7 kHz, quadratic |
| 2 | RESON   | 0..127| 0       | filter damping |
| 3 | ATTACK  | 0..127| 8       | 1 ms .. 4 s, quadratic |
| 4 | DECAY   | 0..127| 40      | 1 ms .. 4 s |
| 5 | SUSTAIN | 0..127| 100     | level |
| 6 | RELEASE | 0..127| 32      | 1 ms .. 4 s |
| 7 | DRIVE   | 0..127| 0       | cubic soft clip |
| 8 | LEVEL   | 0..127| 100     | output |

The desktop module uses 0..127 throughout so a MIDI CC maps one-to-one.  The
microKORG2 wrapper declares the same knobs as 0..1000, because the microKORG2
runtime reads ATTACK/DECAY/SUSTAIN/RELEASE from the unit header for its own
voice envelope; the wrapper scales them back to 0..127 for the core.

## The loadable ABI

```c
const ts_module_t *ts_module(void);
```

`ts_module_t` carries the version, parameter table, opaque instance size and
callbacks.  The host allocates `instance_size` bytes, calls `init`, pushes every
declared default, then renders:

```c
ts_q15_t mono[64];
mod->render(inst, mono, 64);                 /* all voices mixed    */
mod->render_voice(inst, v, lane, 64, stride);/* one voice           */
```

`render()` and `render_voice()` both advance voice state; a host calls one or
the other for a given block.  `voice_on`/`voice_off`/`voice_pitch` are the
low-level path used by oscillator-slot hosts such as microKORG2, where the
platform owns allocation and the amplitude envelope.  `set_env_bypass(1)`
turns the core envelope off for that use.

ABI rules: fields are append-only, `abi_version` is `0x00010000` (major 1),
and a host checks `struct_size >= sizeof(ts_module_t)` before using the vtable.

## Platform wrappers

- **drumlogue**: `wrap/drumlogue/unit.c` exports `unit_header` and the
  `unit_*` callbacks.  Target `(4 << 8) | k_unit_module_synth`.  Stereo float
  on the host side, mono Q15 inside.
- **microKORG2**: `wrap/microkorg2/unit.c` is an oscillator-slot unit.  It
  reads `pitch[8]` and `trigger` from `unit_runtime_osc_context_t`, renders one
  core voice per lane, and ignores `unit_note_on`/`unit_pitch_bend` because the
  runtime has already put both in the context.
- **Compile-in**: `wrap/generic/ts_adapter.c` holds an instance and scratch
  buffer in the `ts_adapter_t` and gives plain
  `init`/`render_stereo`/`note_on`/`set_param` entry points.  Link
  `src/tinysynth.c` and the adapter; fill in the platform callbacks around
  them.  This is the path for Schwung/Move and for a Blackfin DSP build.
- **Blackfin**: the core uses only `int16_t`/`int32_t`/`uint32_t` arithmetic.
  The 64-bit multiplies are at control rate (table scaling, fractional pitch),
  not in the sample loop.  No libm and no libc are required.

## Offline use

```sh
./build/host/tshost build/host/tiny.synthmodule --list
./build/host/tshost build/host/tiny.synthmodule --param 1=120 --seconds 2 --out out.wav
```

`tshost` writes to `<out>.tmp` and renames it, so a rejected argument or a
failed render does not leave an old WAV looking like a new result.

## License

MIT.  See `LICENSE`.
