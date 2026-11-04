# tinysynth

A framework for small integer synth modules.  A module is one `config.h` plus
one `module.c` -- or a Pure Data patch compiled with hvcc -- and from that you
get a `.synthmodule` that loads like `dlsynth`, a drumlogue unit, a
microKORG2 oscillator unit, an NTS-1 mkII oscillator unit, and a compile-in
adapter for other hosts.

- Q15 audio, integer phase, no float in the core (integer modules; an hvcc
  module is float inside, behind the same ABI).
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
modules/pdwave/            Pure Data example, built with hvcc
modules/pdnote/            Pure Data example using notein
host/tshost.c              dlopen host; renders a WAV or prints peak/RMS
host/tshost_wasm.c         WAMR host for the portable wasm32 format
test/ts_test.c             generic checks every module passes
test/wrap_str_test.c       the wrappers' panel readout strings
wrap/logue/                hand-written drumlogue / microKORG2 / NTS-1 mkII ABIs
wrap/drumlogue/unit.c      generic drumlogue synth unit
wrap/microkorg2/unit.c     generic microKORG2 oscillator-slot unit
wrap/nts1mk2/unit.c        generic NTS-1 mkII oscillator unit
wrap/v1/unit.c             generic logue SDK v1 oscillator (NTS-1 mkI, ...)
wrap/generic/              compile-in adapter for other platforms
wrap/wasm/                 wasm32 adapter and the portable module descriptor
wrap/hvcc/                 Pure Data (hvcc) modules; see its README
tools/hvcc-module.sh       regenerate an hvcc module's generated tree
logue/v1/                  the SDK v1 Makefile and project definition
logue/build-v1.sh          builds the three v1 packages in the SDK container
logue/nts1mk2/             the NTS-1 mkII unit Makefile and project definition
logue/build-nts1mk2.sh     builds an NTS-1 mkII unit in the same container
logue/build-armhf-module.sh  builds a module's armhf .synthmodule in the container
test/v1/userosc.h          stand-in for the SDK's <userosc.h>, for the test
test/v1_test.c             the v1 wrapper against a module, natively
test/nts1mk2_test.c        the NTS-1 mkII wrapper against a module, natively
tools/v1-manifest.c        manifest.json from a module's config.h
logue/host/                ELF loader and slot engine for the file host
logue/host/ts_wasm_module.c  WAMR adapter: portable modules in the same slot engine
logue/build-wamr-arm.sh    cross-builds WAMR's fast interpreter for armhf
logue/tshost_drumlogue/    drumlogue unit that loads a module from userfs
logue/tshost_microkorg2/   microKORG2 unit that loads a module from userfs
logue/test/                drives both hosts against real modules (qemu-arm)
web/                       browser host for portable modules
wrap/tracker/              ELF host and synth engine for the Polyend Tracker
test/tracker_host_test.c    the Tracker host against a module, under qemu-arm
tools/tracker-loader.sh    installs the loader into a tracker-ce checkout
tools/tracker-engine.sh    one compiled-in Tracker engine per module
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
- `TS_PARAM_STR_SHORT(id, value)` — the same words abbreviated for a caller
  with less room (`"Sqr"`).  The host unit must fit the knob's name in the same
  eight-character column and asks through `param_str` with the width it has, so
  a value reads `WAV Sqr` there and `Square` in a compiled unit.  Without it the
  host shows the long form alone when that fits.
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
make strcheck MODULE=tiny         # drumlogue + microKORG2 readout strings
make armhf MODULE=tiny            # build/tiny/armhf/tiny-armhf.synthmodule
make aarch64 MODULE=tiny          # build/tiny/aarch64/tiny-aarch64.synthmodule
make cm7 MODULE=tiny              # build/tiny/cm7/tiny-cm7.synthmodule (Tracker)
make wasm MODULE=tiny             # build/tiny/wasm/tiny-wasm.synthmodule
make drumlogue MODULE=tiny        # build/tiny/armhf/tiny.drmlgunit
make mk2 MODULE=tiny              # build/tiny/armhf/tiny.mk2unit
make v1 MODULE=tiny               # bin/tiny.{ntkdigunit,prlgunit,mnlgxdunit}
make nts1mk2 MODULE=tiny          # bin/tiny.nts1mkiiunit
make v1test                       # the v1 wrapper against modules/tiny
make nts1mk2test                  # the NTS-1 mkII wrapper against modules/tiny
make dist MODULE=tiny             # everything the toolchains allow
```
`CROSS_COMPILE` is a *directory* prefix, so the default triple stays intact:
`make armhf CROSS_COMPILE=/opt/cross/bin/`.  Or name a compiler directly:
`ARMHF_CC=/opt/cross/bin/arm-linux-gnueabihf-gcc`.

An hvcc module also needs a C++ cross compiler; `CROSS_COMPILE` supplies it
(`...-g++`), or name `ARMHF_CXX` / `A64_CXX`.  Integer modules do not.

Every local output lands under `build/<module>/`; the v1 packages and the
NTS-1 mkII unit are built in the SDK container and land in `bin/`, because
their SDK Makefiles own the packaging step.  `make clean` removes `build/`.

Module and unit artifacts are ordinary shared objects with no `DT_NEEDED` and
no undefined symbols, which is what keeps them independent of the device's
glibc.  Verify with `readelf -d` and `nm -D -u`.  The host programs
(`tshost`) are normal libc programs and do not take that path.

## Pure Data modules

A module can also be a Pure Data patch.  [hvcc](https://github.com/enzienaudio/hvcc)
compiles `modules/<name>/patch.pd` to a C++ Heavy context; `wrap/hvcc/` adapts
it to `ts_module_t`, so it builds for the same targets and passes the same
checks as an integer module:

```sh
pip install hvcc
tools/hvcc-module.sh pdwave Pdwave   # regenerate modules/pdwave/hv
make MODULE=pdwave host check strcheck

tools/hvcc-module.sh pdnote Pdnote   # a patch that uses notein
make MODULE=pdnote host check strcheck
```

The patch declares its knobs with `@hv_param`; `config.h` and `hv_ids.h` list
them for the framework and the shim.  The generated tree
(`modules/<name>/hv/`) is ignored by git: run the generator after cloning and
whenever the patch changes.  Once it exists, a build needs neither Python nor
hvcc.

`pdwave` takes note pitch on a plain `ts_freq` receiver (hertz) and uses its
`tune` knob as a multiplier.  `pdnote` uses Pd's own `notein` instead: the shim
maps note-on/note-off to hvcc's fixed `__hv_notein` receiver, so the patch gets
`[pitch, velocity, channel]` and needs no `ts_freq`.  A receiver must be either
the note source or a knob, not both; `hvcc-module.sh` prints the plain
receivers, including `__hv_notein`, to put in `hv_ids.h`.

`build/<name>/host/<name>-<arch>.synthmodule` is the desktop file (`x86_64` on
an x86-64 machine; the suffix is `HOST_ARCH`, from the compiler's target
triple).  The drumlogue's `tshost_drumlogue` silently leaves out any file its
ARM ELF loader cannot open, which includes that one.  Build the version for the instrument
with `make MODULE=pdwave armhf`, or, on a host without an ARM C++ cross
compiler:

```sh
bash logue/build-armhf-module.sh pdwave
```

That writes `build/pdwave/armhf/pdwave-armhf.synthmodule`, which goes in the
drumlogue's userfs `Programs/` directory beside `tshost.drmlgunit`.  The
architecture is part of every artifact name because `Programs/` is flat: an
armhf and an aarch64 build of one module would otherwise replace each other,
and the loader would then skip the survivor with only a missing entry to show
for it.  hvcc
modules link with `-Wl,-Bsymbolic` and supply `raise()` so the C++ link leaves
only `R_ARM_RELATIVE` relocations, which is all that loader applies.  The build
also uses `-Os`, LTO and `--gc-sections`; `pdwave` is about 17.7 KB stripped
(13.9 KB of code), against 26 KB without them.

An hvcc module is float inside and single-instance, and the ABI has no audio
input.  Those are deliberate trade-offs of this engine rather than properties
of the framework; `wrap/hvcc/README.md` has the full list.

## Offline use

```sh
./build/tiny/host/tshost build/tiny/host/tiny-x86_64.synthmodule --list
./build/tiny/host/tshost build/tiny/host/tiny-x86_64.synthmodule \
    --param 1=120 --seconds 2 --out out.wav
./build/drums/host/tshost build/drums/host/drums-x86_64.synthmodule \
    --note 36 --seconds 1 --out kick.wav
```

`tshost` writes to `<out>.tmp` and renames it, so a rejected argument or a
failed render does not leave an old WAV looking like a new result.

## Portable modules: wasm32

A module can also be built as a small wasm32 file.  It is optional: the
`.synthmodule` builds above remain the fast native path for the instruments.
The wasm file exists so the same engine can be embedded in another host
without a cross compiler, an ELF loader or a platform ABI.

```sh
make wasm MODULE=tiny
# build/tiny/wasm/tiny-wasm.synthmodule
```

The Makefile uses `/opt/emsdk/upstream/bin/clang` when the Emscripten SDK is
installed there and falls back to `clang`/`clang++` on `PATH`; override
`WASM_CC` / `WASM_CXX` for another wasm-capable clang.

The module has **no imports**: no WASI, no libc, no allocator, no host
callbacks.  It exports one descriptor and a flat set of functions; audio
stays Q15 in linear memory:

```c
uint32_t ts_wasm_info_ptr(void);
int32_t  ts_wasm_init(uint32_t samplerate, uint32_t max_frames);
void     ts_wasm_render(uint32_t frames);
void     ts_wasm_note_on(uint32_t note, uint32_t velocity);
void     ts_wasm_set_param(uint32_t id, int32_t value);
/* ...see wrap/wasm/ts_wasm.h for the rest */
```

`ts_wasm_info_ptr()` returns a `ts_wasm_info_t` offset: magic, ABI version,
name, parameter table, instance and audio buffer offsets.  The descriptor is
a pointer-free projection of `ts_module_t` because wasm function pointers are
table indices and strings are linear-memory offsets.  Each wasm instance owns
one static module instance, so a host that wants two modules creates two
instances.

The build disables reference types and the overlong `call_indirect` encoding,
which keeps the file loadable by the older WAMR runtime used in the
experiments as well as by current runtimes.  Sizes of the four examples,
stripped:

| module | wasm |
| --- | ---: |
| tiny | 11,123 B |
| drums | 7,585 B |
| pdwave | 17,947 B |
| pdnote | 23,538 B |

`make wasmhost` builds `host/tshost_wasm.c` against
[WAMR](https://github.com/bytecodealliance/wasm-micro-runtime), with the same
command line as `tshost`:

```sh
make wasmhost MODULE=tiny \
    WAMR_DIR=/path/to/wasm-micro-runtime \
    WAMR_LIB=/path/to/libvmlib.a
./build/tiny/host/tshost_wasm build/tiny/wasm/tiny-wasm.synthmodule --list
./build/tiny/host/tshost_wasm build/tiny/wasm/tiny-wasm.synthmodule \
    --param 1=120 --seconds 2 --out out.wav
```

Verified against the native modules: `tiny` and `drums` render byte-identical
WAVs; the hvcc examples (`pdwave`, `pdnote`) differ by at most 1 LSB on a few
samples, with the same peak and RMS (the wasm build drops the native link's
LTO and has its own float code generation).

### On the instrument

The drumlogue host unit loads the same files.  Build it with WAMR:

```sh
WASM=1 WAMR_DIR=/path/to/wasm-micro-runtime bash logue/build-drumlogue.sh
```

That first cross-builds WAMR's fast interpreter for armhf inside the SDK
container (`logue/build-wamr-arm.sh`, no cmake), then links it into
`bin/tshost.drmlgunit`.  The unit scans Programs for `.synthmodule` files as before, and a portable one wears
the same extension -- it is wasm inside a file named `<name>-wasm.synthmodule`,
told from a native build of the same module by the first bytes of the file.
Both list under the name each module gives itself, and each portable module
runs in one WAMR instance behind the same `ts_module_t` the slot engine
already drives.  The interpreter is built with
the fast interpreter, no WASI and software bounds checks -- the last because a
unit is a plugin in the audio daemon and must not install WAMR's SIGSEGV
handler -- and adds roughly 150 KB of text to the unit.

Only the daemon's audio thread enters a module instance.  `unit_render` runs
on that thread, so the unit's other callbacks -- notes, gates, bend, tempo --
record an event in a small queue and `unit_render` plays it before the next
block; the selection and the knobs were already deferred the same way.  A
native module happens to survive two threads at once because its callbacks
only touch its own state, but WAMR's interpreter executes shared per-instance
state, and a note arriving mid-render corrupted it.  The one callback that
must answer inline, `unit_get_param_str_value` for the panel's readout, is
serialized with the adapter's lock instead.

There is no AOT or JIT here.  WAMR's JIT has no ARMv7 back end and its AOT
files are produced offline by `wamrc` as ARM machine code -- a native build
wearing a wasm source.  A portable module on the drumlogue runs in the fast
interpreter, so the interpreter is compiled `-O2` (about 45% faster than the
`-Os` build it replaces) to fit the audio thread's 1 ms deadline.

`bash logue/test/run-wasm.sh` builds the same interpreter and drives the
adapter under qemu-arm against the four examples.

### In the browser

`web/` is a small host for the same files using the browser's own WebAssembly
(no WAMR): it reads the descriptor, shows the module's parameters as knobs,
and renders it with the Web Audio API, with an on-screen keyboard and Web MIDI.
Serve the repository root and open the page:

```sh
python3 -m http.server
# http://localhost:8000/web/
```

Load a build (`build/tiny/wasm/tiny-wasm.synthmodule`) with the file picker,
drop it on the page, or link straight to one with
`?src=../build/tiny/wasm/tiny-wasm.synthmodule`.  A native `.synthmodule` is
refused with a message saying so, rather than a WebAssembly parse error.  The page uses regine-wasm's Rehost
styling.  It needs no build step; the only files are `web/index.html`,
`web/style.css`, `web/app.js`, `web/ts-wasm-loader.js` and two components.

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
- **NTS-1 mkII**: `wrap/nts1mk2/unit.c` is the other oscillator-slot unit, but
  the SDK 2.0 runtime gives it one voice, a pitch in the context and ten
  parameters.  It is built by the SDK's Cortex-M7 Makefile into a
  `.nts1mkiiunit` (see below).
- **Compile-in**: `wrap/generic/ts_adapter.c` holds an instance and scratch
  buffer in `ts_adapter_t` and gives plain
  `init`/`render_stereo`/`note_on`/`set_param` entry points.  Link the module
  and the adapter; fill in the platform callbacks around them.  This is the
  path for Schwung/Move and for a Blackfin DSP build.
- **Blackfin**: the core uses only `int16_t`/`int32_t`/`uint32_t` arithmetic.
  The 64-bit multiplies are at control rate (note increments, fractional
  pitch), not in the sample loop.  No libm and no libc are required.

The compiled logue wrappers answer `unit_get_param_str_value` with the value
alone — `"64"`, `"Saw"` — because the knob's name is already in the
`unit_header` row, generated from the module's `config.h`.  Prefixing the name
there printed it twice, once by the panel from the header and once by the
wrapper, and left the narrow value column with no room for the value.  Values
above 127 and negative ranges are written in full; the range is whatever the
module declared.

A logue device asks for that string only when the parameter is declared
`k_unit_param_type_strings`; for every other type it formats the value itself
and the name never appears.  All three wrappers therefore declare every
parameter as strings, as `rgkphost_drumlogue`'s `header.c` does.  The module's
own type is still what `ts_module()` reports, so a host that is not a logue
device keeps it.  On microKORG2 the readout is the module's value, not the
published 0..1000 knob position, and it is already right before `unit_init` has
run.

The host units are the exception: their header can only label a slot `P 1`, so
the hosted module's name has to travel in the string.  They follow rgntsynth's
budget — the device's value column is eight characters (regine's
`nfxhost_platform.h`), at most three of them the name — and drop the name
entirely when the value needs the column.  The value's words are asked of the
loaded module with the room that is left, so the same `Square` is `Sqr` there
and the long form in a compiled unit.  See `ts_host_slot_readout`.

## logue SDK v1: NTS-1 mkI, prologue, minilogue xd

`wrap/v1/unit.c` is the third compiled wrapper and the one with the least host
underneath it.  The three v1 devices load an oscillator the same way — a
64-byte hook table in `.hooks`, seven entry points, a payload linked into 32KB
at `0x20000000` — and their platform directories differ only in the id that
table carries and in the package extension.  So one source is built three
times, once against each platform directory's headers:

```sh
make v1 MODULE=tiny                       # needs a logue-sdk checkout
bash logue/build-v1.sh                    # the same, all three devices
bash logue/build-v1.sh prologue           # one device
DEV_ID=1920103542 PRG_ID=7 MODULE=drums \
    bash logue/build-v1.sh                # a second program, same developer
```

`LOGUE_SDK_PATH` defaults to `~/Projects/logue/logue-sdk`; the build runs in
`ghcr.io/gbraad-logue/logue-sdk/dev-env:latest` with the SDK mounted read-only
and `GCC_BIN_PATH=/usr/bin`, because the v1 environments the image ships name a
toolchain it does not contain.

```
bin/<module>.ntkdigunit    nutekt-digital   NTS-1 mkI
bin/<module>.prlgunit      prologue
bin/<module>.mnlgxdunit    minilogue-xd
```

There is no `.nts1unit`: the NTS-1 mkI reads the nutekt-digital package.  The
three payloads are one build of one source and differ in one byte, the
platform id at offset 8; the build script checks that and reports it.  The
manifest's `platform` field is the one thing the sources cannot derive, so it
is rewritten per device in the staged copy.

Unlike the drumlogue and microKORG2 host units (`logue/tshost_*`), a v1 package
carries the module it plays: these devices give a unit no filesystem to scan
and 32KB to live in, so `modules/<module>/module.c` is linked with the wrapper
rather than loaded at run time.

An hvcc module takes the same path — `make v1 MODULE=pdwave` links the
generated tree and `wrap/v1/unit.c` into the unit.  The v1 budget is the tight
one: `-Os`, LTO and `--gc-sections` are on there too, and `pdwave` takes
12,220 of the 32,768 bytes the linker script allows (12,832 bytes `.bss`),
`pdnote` 13,524.  Both leave room for the six parameters and the note stream;
without LTO `pdwave` was 16,504.

The manifest itself is generated, never checked in: `tools/v1-manifest.c`
expands the module's `config.h` into `manifest.json`, so the parameter ranges
a device reads are the ones the wrapper and the compiled units read, not a
second copy.  Its identity comes from `wrap/v1/ts_v1.h` — dev_id 1920103542,
shared with the RD1, Birds, Frogs, Hakkuh and Morsen v1 units, and prg_id 6 for
this one.

What a v1 oscillator does not have shapes the wrapper:

- **Six edit parameters, whatever the module declares.**
  `TS_V1_PARAM_COUNT` caps the list at six, the manifest declares the same
  number, and `_hook_param` refuses anything past it rather than folding it
  onto the shape parameter.  A module that declares more keeps its declared
  defaults for the rest.
- **No velocity.** Every note-on is 127.
- **No tempo, aftertouch or gates.**
- **Pitch on every block.** The high byte is the note and the low byte the
  fraction, and the device's glide, bend and vibrato live in it, so it is
  published to every voice every block rather than once at note-on.
- **Q31 output.** The module's Q15 sample times 65536; the multiply is not a
  left shift, because shifting a negative `int32_t` left is undefined and this
  is the audio path.
- **The envelope is the module's.** Nothing on these devices owns an amplitude
  envelope for a user oscillator, so the wrapper sets `set_env_bypass(0)` and
  the module's own ADSR runs.

`make v1test` builds the wrapper natively against `test/v1/userosc.h` (a
stand-in at the SDK's values, since the real header pulls in CMSIS and the FPU
intrinsics) and compares every block it renders with a module instance driven
directly — defaults, an edit parameter, the six-parameter boundary, the pitch
fraction, a block longer than `TS_MAX_FRAMES`, and mute.  It runs against
`modules/tiny` whatever `MODULE` says, because the sixth parameter there is
SUSTAIN and the seventh RELEASE, which is what makes the cap observable.

That test proves the wrapper, not the package.  Loading the package is a manual
run on the instrument; regine's `rgnthost_drumlogue` v1 loader suite
(`test/v1.sh` in that unit) is the only loader here that can place a v1 unit
off a device, and it is a necessary condition rather than the verdict.

## NTS-1 mkII: logue SDK 2.0, Cortex-M7

`wrap/logue/nts1mk2_unit.h` mirrors the SDK 2.0 ABI by hand and
`wrap/nts1mk2/unit.c` is the fourth compiled wrapper.  The instrument is a
Cortex-M7 whose units are shared objects loaded from `.nts1mkiiunit` packages,
so the SDK's own `platform/nts-1_mkii` Makefile builds this one; the tree keeps
only its project definition in `logue/nts1mk2/`.

```sh
make nts1mk2 MODULE=tiny                  # bin/tiny.nts1mkiiunit
make nts1mk2 MODULE=pdwave                # an hvcc module takes the same path
UNIT_ID=0x12345678 make nts1mk2 MODULE=tiny
```

`LOGUE_SDK_PATH` defaults to `~/Projects/logue/logue-sdk`, which must be SDK
2.0 (a checkout with the `nts-1_mkii` platform).  As with v1, the build runs in
the dev-env container; the SDK is mounted read-only, and its `common/` and
`ld/` are copied into the container's writable `/workspace` because the SDK's
environment writes a session backup under `HOME` and its Makefile expects the
project inside the platform tree.  The unit id is `UNIT_ID` or, by default, a
CRC of the module name, so two modules built here cannot claim one slot; the
developer id is the one the v1 units carry (`DEV_ID` overrides it).

What the runtime gives the unit, and what the wrapper does with it:

- **Ten parameters.** The first two are the A/B knobs; the rest are under the
  encoder with OSC held.  Every row is declared
  `k_unit_param_type_strings`, so the module's enum words come from
  `TS_PARAM_STR` and a plain value is written in decimal.  The device passes
  values within the row's declared range, so the module's own ranges are used
  unchanged — unlike microKORG2, there is no 0..1000 scaling.
- **Pitch every block.** `unit_runtime_osc_context_t.pitch` carries the note
  (high byte) and fraction (low byte) with glide and bend already applied; it
  is republished to every voice as Q16.16 on every block.
  `unit_pitch_bend()` is a no-op for that reason — applying it as well would
  bend twice.
- **Gates.** The sequencer's gate arrives as note 0xFF, which is not a MIDI
  note, so `unit_note_on`/`unit_note_off` route it to the module's
  `gate_on`/`gate_off`; real notes go to `note_on`/`note_off`.
- **The envelope is the module's.** The unit owns its amplitude EG, so the
  wrapper sets `set_env_bypass(0)` and the module's own ADSR runs; the
  instrument adds none.
- **Float output.** The module's Q15 sample over 32768, matching the Cortex-M7's
  hard float.

The header is 408 bytes generated from `config.h`: target `0x0504` (platform 5,
oscillator module 4), API 2.0.0, the module's name and its parameters.  A
package is a stripped, dynamically linked shared object with no `DT_NEEDED` and
no undefined dynamic symbols; `logue/build-nts1mk2.sh` reports the ELF type,
the header size, those two checks and the section sizes.  Everything except the
eighteen entry points and `unit_header` is compiled hidden, which keeps the
generated C++ tree's names out of the dynamic symbol table; the one exception
is the SDK's `_unit_base.c`, whose weak fallbacks must stay default or the
linker's visibility merge would hide the wrapper's strong definitions too.
`tiny` is 8,744 bytes (4,680 of code); the hvcc modules are `pdwave` at 18,336
(13,590 code, 12,948 `bss` — mostly the generated context and arena) and
`pdnote` at 21,424 (16,704 code), both under 32 KB.  LTO is deliberately not
enabled: the SDK's own Makefile notes that it breaks the PLT code a shared unit
needs.  `-ffunction-sections`, `-fdata-sections` and `--gc-sections` drop what
a patch never reaches instead.

`make nts1mk2test` builds the wrapper natively and compares it with a module
instance driven directly, the way `make v1test` does: the descriptor refusals,
the header rows, the pushed defaults, clamped values, the readout strings,
per-block pitch, the no-op bend, a block longer than `TS_MAX_FRAMES`, the gate
note, all-notes-off and teardown.  Like the v1 test it proves the wrapper, not
the package: loading it is a manual run on the instrument.

## Host unit: a module loaded from the device filesystem

`wrap/drumlogue` and `wrap/microkorg2` compile one module into the unit.  The
**host unit** in `logue/tshost_*` is the other arrangement, after regine's
`rgntsynth`: one unit that scans a directory at init and lets the panel pick
which `.synthmodule` to run.

- **UNIT** is knob 1.  Its readout is the loaded module's own name, taken from
  the file, not the filename.
- Every later knob is one of the module's parameters, named and ranged by the
  file.  drumlogue pages hold four knobs, so UNIT plus three blanks and then
  P 1 .. P 9 from page 2; microKORG2 pages hold three and five, so UNIT plus
  two blanks and then P 1 .. P 9.  A slot the loaded module does not declare
  reads `---`.
- Selecting a module seeds every slot from the module's declared `init`, and a
  fresh part's replay window is read as "nothing stored here" so it does not
  overwrite those defaults with zeros.
- A delivered knob position is a *turn, not a sweep*, and every slot counts
  them: one position the device sends moves the value by one, from wherever it
  sits, and a burst moves it by one for each eight positions of travel.  Mapped
  proportionally, `WAVE` 0..3 would need a quarter of the dial per value;
  counted in sixteenths (rgntsynth's `kStepQuantum`) the rule assumed a detent
  moves the number by 64, and on the instrument it moves by one or two — so
  both left `WAVE` needing dozens of turns before anything changed.  A position
  repeated unchanged is a panel redraw, not a turn, and the ends of the travel
  are the parameter's own minimum and maximum.  The readout follows the value's
  position, not the encoder's.
- The value's words come from the loaded module (`ts_module_t.param_str`), not
  from the host's header, which was written before the module was chosen: the
  module answers with the longest spelling that fits the room it is given, so a
  slot reads `WAV Sqr` where the compiled unit has room for `Square` and the
  host has three characters of name to spare.
- Knob moves are applied on the render thread, never in the `unit_set_param_*`
  callback.

The scanned directory is the device's userfs Programs directory:
`/var/lib/drumlogued/userfs/Programs` on the drumlogue and
`/var/lib/microkorgd/userfs/Programs` on the microKORG2 — the same paths
regine's `regroove_paths.h` gives.  `TINYSYNTH_DIR` overrides it, which is how
the test and a desktop `dlhost`/`mkhost` run use them.

The unit itself installs like any other: the drumlogue's `Units/` directory,
or logue-cli or the Editor on the microKORG2.  The `.synthmodule` files go in
Programs.  The
drumlogue's userfs export is flat — a module written to a subdirectory of
Programs is written and simply invisible — so every module sits beside every
other file there.

A drumlogue unit built with `WASM=1` (see
[On the instrument](#on-the-instrument)) scans Programs for portable modules as
well and lists them in the same UNIT list; `tiny-wasm.synthmodule` and
`tiny-armhf.synthmodule` then appear as two entries under the same name.  The native file remains the fast path.  The microKORG2 host renders per
voice lane through `render_voice`, which the portable adapter does not provide,
so it keeps loading native files only.

The loader (`logue/host/ts_elf.c`) maps the module itself instead of calling
`dlopen`, whose presence on the device is not proven.  A module needs no
symbols and no library references, so the loader only has to copy its
`PT_LOAD` segments, apply `R_ARM_RELATIVE` fixups, flush the instruction cache
and look up `ts_module` through `DT_HASH` or `DT_GNU_HASH`.  Another
relocation type in `.rel.dyn` is refused rather than guessed at, which is why
an hvcc module links with `-Wl,-Bsymbolic` and defines `raise()`.

```sh
bash logue/build-drumlogue.sh      # bin/tshost.drmlgunit (SDK Docker image)
WASM=1 WAMR_DIR=/path/to/wasm-micro-runtime \
    bash logue/build-drumlogue.sh  # the same unit, also loading portable modules
bash logue/build-microkorg2.sh     # bin/tshost.mk2unit
bash logue/build-armhf-module.sh pdwave   # build/pdwave/armhf/pdwave-armhf.synthmodule
bash logue/test/run.sh             # both, under qemu-arm, against real modules
bash logue/test/run-wasm.sh        # the wasm path, under qemu-arm
```

The build scripts run the logue SDK's own Makefile with the standard
`ghcr.io/gbraad-logue/logue-sdk/dev-env` toolchain, so the output links
against the device's glibc.  `.github/workflows/build-units.yml` runs the same
two scripts on every push and uploads `bin/`.

The test proves the file is found, mapped, relocated and driven through the
unit's entry points.  It also stages the desktop (wrong-architecture) build in
the same directory and asserts that the scan finds only the two ARM modules,
so the wrong file is skipped rather than loaded.  It cannot prove the
instrument's loader accepts the unit, and qemu cannot see a stale instruction
cache — the board is the verdict.

## Polyend Tracker+ and Tracker Mini

The Tracker runs an i.MX RT1064: one Cortex-M7 with Thumb-2 only, hard float,
and no ARM state at all.  The community `tracker-ce` firmware tree has the
PolySynth SDK, so a custom engine can live in the firmware — but nothing in it
reads a file, so the loader has to be part of the firmware too.

`make cm7 MODULE=tiny` builds the same module for that CPU:
`build/tiny/cm7/tiny-cm7.synthmodule`, compiled with
`-mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfloat-abi=hard -fPIC -shared -nostdlib`.
It relocates with `R_ARM_RELATIVE` only, like every other target, so the same
ELF loader applies; an armhf or aarch64 build cannot run here.

The files go in `/synthmodules` at the top of the SD card.  The folder is
ordinary FatFS, so hot-plug and the firmware's file pools are untouched:

```
/synthmodules/tiny-cm7.synthmodule
/synthmodules/drums-cm7.synthmodule
```

`tools/tracker-loader.sh --install ~/Projects/polyend/tracker-ce` makes the
firmware change.  The script copies the host (`ts_tracker_host.c`,
`ts_tracker_elf.c`, `ts_tracker_loader_engine.h`) and the device platform
(`platform_tracker.cpp`) into `core/synth/engines/ts_loader/`, adds one C
source line to `core/makefile`, and makes the five SDK edits: an
`InstrumentTypeId::kTsLoader`, a registry entry, an entry in `kSynthTypes`,
and the name and icon arrays in `SynthEditor.cpp` and `SynthPatchEditor.cpp`.
Every edit is guarded, so running it twice is harmless; `--check` compiles the
engine against the checkout's headers without touching it.  Then build the
firmware the usual way (`make plus`, `make mini`).

The engine appears in the instrument list as **TS**.  Its first parameter is
the module, spelled with the module's own name; selecting one rebuilds the
parameter list, the voice count and the six macro knobs from the file, exactly
as the drumlogue host unit does.  The module's own parameters follow the
selector, so all nine survive.  A voice keeps its module while the selector
moves; a patch stores the index and the values, not the file.

The platform side is `wrap/tracker/platform_tracker.cpp`.  Directories and
files go through the firmware's `Platform::getFileSystem()`, so FatFS and the
SD bookkeeping stay where the firmware put them.  Images are mapped into a
1 MiB `__NOINIT(EXTERNAL_RAM)` arena — the linker already marks external SDRAM
read-write-execute and there is no MPU — and `SCB_DCCMVAC`/`SCB_ICIMVAU` flush
the written code out of the data cache before the first call.  The scan runs
once, lazily, on the main thread when the first voice or editor is built; the
render path only ever calls the module.

`make trackerhost MODULE=tiny` builds the same host and loader against the
POSIX platform and drives `build/tiny/armhf` under qemu-arm, which proves the
scan, the relocation, the `ts_module` lookup and the audio; the test is
`test/tracker_host_test.c`.  Point the same binary at a `cm7` directory to
exercise the Thumb-2 build.  What qemu cannot prove is the SDRAM arena on the
real board, so flash it and play a note.

The original Tracker (MK66, Cortex-M4F) has no synthetic instrument in the
firmware, so this is Tracker+ and Tracker Mini only.

## License

MIT.  See `LICENSE`.
