# tinysynth

A framework for small integer synth modules.  A module is one `config.h` plus
one `module.c`; from that you get a `.synthmodule` that loads like `dlsynth`,
a drumlogue unit, a microKORG2 oscillator unit, and a compile-in adapter for
other hosts.

- Q15 audio, integer phase, no float in the core.
- No libc, no `malloc`, no `DT_NEEDED`: a module is freestanding and does not
  care which glibc the device has.
- At most 9 parameters and 8 voices; names fit the smallest platform.
- MIT.

## Start a module

```sh
make new NAME=fmbass
$EDITOR modules/fmbass/config.h     # name, voices, parameters
$EDITOR modules/fmbass/module.c     # the DSP
make check MODULE=fmbass
make MODULE=fmbass
```

`modules/template` is the scaffold; `modules/tiny` is a complete worked example
(8 voices, oscillator -> filter -> drive -> ADSR).

## Two examples, one code path

- `modules/tiny` — a synth with 9 parameters, 8 voices, ADSR and pitch bend.
- `modules/drums` — a drum module with 8 parameters of its own, one-shot
  voices, and GM notes 36 (kick) and 38 (snare).

Neither is special: the ABI, the wrappers and the test runner ask `ts_module()`
for the name, voice count and parameter table.  A module that wants different
knobs, different ranges, a fixed note map and no sustain at all is the same
configuration and the same build.

## Layout

```
include/tinysynth.h        the loadable ABI (ts_module_t)
include/ts_config.h        expands a module's config.h into declarations
include/ts_dsp.h           optional integer DSP helpers (osc, SVF, ADSR, ...)
include/ts_tables.h        sine and phase-increment tables
modules/<name>/config.h    name, voice count, parameter list
modules/<name>/module.c    the module, exports ts_module()
modules/<name>/test.c      optional module-specific checks
modules/template/          starting point
modules/tiny/              synth example
modules/drums/             drum example (GM kick and snare)
host/tshost.c              dlopen host; renders a WAV or prints peak/RMS
test/ts_test.c             generic checks every module passes
test/wrap_str_test.c       the wrappers' panel readout strings
wrap/logue/                hand-written drumlogue / microKORG2 ABIs
wrap/drumlogue/unit.c      generic drumlogue synth unit
wrap/microkorg2/unit.c     generic microKORG2 oscillator-slot unit
wrap/generic/              compile-in adapter for other platforms
tools/ts-new.sh            scaffold script
```

## The module config

A parameter is declared once, in `TS_MODULE_PARAMS`:

```c
#define TS_MODULE_NAME   "Fmbass"
#define TS_MODULE_VOICES 4

#define TS_MODULE_PARAMS(X)                        \
    X(WAVE,   0,   3, 0,   0, TS_PTYPE_ENUM)       \
    X(RATIO,  0, 127, 0,  64, TS_PTYPE_NONE)       \
    X(LEVEL,  0, 127, 0, 100, TS_PTYPE_NONE)
```

`X(Name, min, max, center, init, type)`.  `ts_config.h` turns that into
`TS_P_WAVE` ... `TS_P_COUNT` and into the `ts_param_t` table, so the module,
the drumlogue header and the microKORG2 header cannot disagree.  `Name` is also
the name the panel readout carries in front of the value, so it has to identify
the parameter and fit the microKORG2's 8 characters.

Optional, in the same file:

- `TS_MK2_SCALE_1000` — publish non-enum parameters on the microKORG2's 0..1000
  knob scale and scale them back for the core.  `modules/tiny` uses it.
- `TS_PARAM_STR(id, value)` — the value's own words in the panel readout
  (`"Saw"`, `"1/8"`); without it the value is decimal.  The wrappers put the
  parameter's name in front, so the slot reads `WAVE Saw`.
- `TS_MODULE_TEST_NOTE` — the note the generic checks play.  Default 60; a
  note-mapped module such as `modules/drums` sets 36.

Limits are checked at compile time: 9 parameters, 8 voices, a 13-character
name on drumlogue and 8 on microKORG2.

## Writing the DSP

`modules/template/module.c` is the smallest working module.  The rules that
keep it loadable everywhere:

- no libc, no `malloc`, no float in the audio path;
- do not divide by a runtime value — that pulls a libgcc helper which traps
  through libc's `raise()`, and a freestanding module has neither;
- keep the instance inside `TS_MAX_INSTANCE_BYTES`;
- append to `ts_module_t`, never reorder it.

`ts_dsp.h` provides `ts_osc`, `ts_sine`, `ts_svf_lp`, the Q15.16 ADSR, a
shift/subtract `ts_udiv`, and `ts_zero` (a volatile loop, so the compiler
cannot turn a struct clear into a `memset`).  Using it is optional; nothing in
the ABI depends on it.

`render()` mixes all voices into mono Q15.  `render_voice()` renders one voice
with a sample stride; oscillator-slot hosts call it.  A host calls one or the
other for a given block — both advance voice state.

The generic checks require a note at the declared defaults to be audible and a
released note to reach silence, so a module that defaults to silence (or has an
endless release) is a design error, not a test failure to work around.

### Note-mapped and one-shot modules

`modules/drums` shows the other shape.  A voice is triggered by a note (36 or
38) instead of tracking pitch, and decays on its own: `note_off` is a no-op,
while `voice_off` still stops a lane because oscillator-slot hosts gate voices
per block.  It sets `TS_MODULE_TEST_NOTE 36` so the generic checks play a note
it maps, and it ignores `set_env_bypass` — a drum's decay is the sound, not a
host-supplied envelope.

## Build

```sh
make MODULE=tiny                  # native host + checks
make check MODULE=tiny            # run the checks
make strcheck MODULE=tiny         # check both wrappers' readout strings
make armhf MODULE=tiny            # 32-bit armhf module and host
make aarch64 MODULE=tiny          # 64-bit arm module
make drumlogue MODULE=tiny        # build/tiny/armhf/tiny.drmlgunit
make mk2 MODULE=tiny              # build/tiny/armhf/tiny.mk2unit
make dist MODULE=tiny             # everything the toolchains allow
```

`CROSS_COMPILE` is a *directory* prefix, so the default triple stays intact:
`make armhf CROSS_COMPILE=/opt/cross/bin/`.  Or name a compiler directly:
`ARMHF_CC=/opt/cross/bin/arm-linux-gnueabihf-gcc`.

Every output lands under `build/<module>/`; `make clean` removes all of them.

Module and unit artifacts are ordinary shared objects with no `DT_NEEDED` and
no undefined symbols, which is what keeps them independent of the device's
glibc.  Verify with `readelf -d` and `nm -D -u`.  The host programs
(`tshost`) are normal libc programs and do not take that path.

## Offline use

```sh
./build/tiny/host/tshost build/tiny/host/tiny.synthmodule --list
./build/tiny/host/tshost build/tiny/host/tiny.synthmodule \
    --param 1=120 --seconds 2 --out out.wav
./build/drums/host/tshost build/drums/host/drums.synthmodule \
    --note 36 --seconds 1 --out kick.wav
```

`tshost` writes to `<out>.tmp` and renames it, so a rejected argument or a
failed render does not leave an old WAV looking like a new result.

## The loadable ABI

```c
const ts_module_t *ts_module(void);
```

`ts_module_t` carries the version, parameter table, opaque instance size and
callbacks.  The host allocates `instance_size` bytes, calls `init`, pushes every
declared default, then renders.

ABI rules: fields are append-only, `abi_version` is `0x00010000` (major 1),
and a host checks `struct_size >= sizeof(ts_module_t)` before using the vtable.

## Platform wrappers

- **drumlogue**: `wrap/drumlogue/unit.c` exports `unit_header` and the
  `unit_*` callbacks.  Target `(4 << 8) | k_unit_module_synth`.  Stereo float
  on the host side, mono Q15 inside.  The parameter table is expanded from the
  module config.
- **microKORG2**: `wrap/microkorg2/unit.c` is an oscillator-slot unit.  It
  reads `pitch[8]` and `trigger` from `unit_runtime_osc_context_t`, renders one
  core voice per lane, and ignores `unit_note_on`/`unit_pitch_bend` because the
  runtime has already put both in the context.
- **Compile-in**: `wrap/generic/ts_adapter.c` holds an instance and scratch
  buffer in `ts_adapter_t` and gives plain
  `init`/`render_stereo`/`note_on`/`set_param` entry points.  Link the module
  and the adapter; fill in the platform callbacks around them.  This is the
  path for Schwung/Move and for a Blackfin DSP build.
- **Blackfin**: the core uses only `int16_t`/`int32_t`/`uint32_t` arithmetic.
  The 64-bit multiplies are at control rate (note increments, fractional
  pitch), not in the sample loop.  No libm and no libc are required.

Both logue wrappers answer `unit_get_param_str_value` with the parameter's name
and its value — `"CUTOFF 64"`, `"WAVE Saw"` — the same shape regine's `rgkphost`
units give their hosted FX slots.  A panel draws that string instead of the
number, so it is the only place the name can come from.  Values above 127 and
negative ranges are written in full; the range is whatever the module declared.

A logue device asks for that string only when the parameter is declared
`k_unit_param_type_strings`; for every other type it formats the value itself
and the name never appears.  Both wrappers therefore declare every parameter as
strings, as `rgkphost_drumlogue`'s `header.c` does.  The module's own type is
still what `ts_module()` reports, so a host that is not a logue device keeps
it.  On microKORG2 the readout is the module's value, not the published 0..1000
knob position, and it is already right before `unit_init` has run.

The device's own value column was measured at eight characters (regine's
`nfxhost_platform.h`), so a longer readout is ellipsised on the instrument
although regine's panel draws it whole.  A module whose names must be readable
on the hardware's own display should keep the name and value inside that.

## License

MIT.  See `LICENSE`.
