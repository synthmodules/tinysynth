# Pure Data modules (hvcc)

An hvcc module is a Pure Data patch compiled by
[hvcc](https://github.com/enzienaudio/hvcc) into the same `ts_module_t` ABI as
a hand-written module.  The patch is the DSP; `wrap/hvcc/ts_hv_module.c` is the
adapter that gives it voices, an envelope and the framework's callbacks; the
existing wrappers and `tshost` do not know the difference.

`modules/pdwave` is the worked example: `osc~` through `lop~`, three knobs.
`modules/pdnote` shows Pd's `notein`: the ABI's notes drive the patch's note
stream directly, with no `ts_freq` receiver.

## Layout

```
modules/<name>/patch.pd     the Pure Data patch
modules/<name>/config.h     name, voices, TS_MODULE_PARAMS
modules/<name>/hv_ids.h     constructor and receiver hashes -> the shim
modules/<name>/hv/          hvcc output, generated (do not edit)
tools/hvcc-module.sh        regenerate hv/ from the patch
wrap/hvcc/ts_hv_module.c    ts_module_t over one Heavy context per voice
wrap/hvcc/ts_hv_bridge.*    C entry points over hvcc's C++ context
wrap/hvcc/ts_hv_arena.c     static bump allocator
wrap/hvcc/ts_hv_libc.c      malloc/memcpy/stdio for the -nostdlib module
wrap/hvcc/ts_hv_math.h      freestanding libm subset for hvcc
wrap/hvcc/freestanding/     shadow <stdio.h>, <stdlib.h>, ... for the above
```

A module is recognised by `hv_ids.h`; the Makefile then builds its generated
tree as objects and links with the C++ driver.  Nothing changes for integer
modules.

## Adding one

1. Write `modules/<name>/patch.pd`.  Mark each knob:

   ```
   #X obj 40 40 r cutoff @hv_param 0 127 96;
   ```

   Keep `ts_freq` (note pitch) and `ts_gate` (if used) as plain receivers; mark
   only patch controls `@hv_param`.  Declare the knobs in `config.h` in the
   same order as `TS_HV_PARAM_RXS`, with the same range (the hosts' knobs are
   small integers; scale inside the patch to get hertz, milliseconds, and so
   on).
2. Generate the tree:

   ```sh
   pip install hvcc
   tools/hvcc-module.sh <name> <HeavyName>
   ```

3. Write `hv_ids.h`:

   ```c
   #include "Heavy_<HeavyName>.h"
   #define TS_HV_NEW hv_<HeavyName>_new_with_options
   #define TS_HV_RX_TS_FREQ 0x...      /* plain receiver, hash from the script */
   #define TS_HV_PARAM_RXS \
       HV_<HEAVYNAME>_PARAM_IN_CUTOFF, HV_<HEAVYNAME>_PARAM_IN_LEVEL
   #define TS_HV_POOL_KB 2
   #define TS_HV_INQ_KB  2
   #define TS_HV_POOL_BYTES 8192
   ```

   A receiver marked `@hv_param` gets a `HV_<HEAVYNAME>_PARAM_IN_<NAME>`
   constant in the generated header.  Any other receiver (`ts_freq`, `ts_gate`,
   a plain `r`) has no constant, so copy its hash from what the script prints
   under "plain receivers".  Internal names such as `__hv_notein` appear there
   too.
4. `make MODULE=<name> check` and `make MODULE=<name> host`.

The script prints the receiver constants after each regeneration; a renamed
receiver in Pd is a renamed constant in `hv_ids.h`.

## What the shim supplies

- **Voices.** One Heavy context per voice, allocated from a static arena.  The
  patch does not need a `poly~`; the ABI's voice calls create, start and stop
  contexts.  `TS_MODULE_VOICES 1` is the common case.
- **Envelope.** A fixed 2 ms / 30 ms / 100% / 32 ms ADSR around every voice,
  because a Pd patch has no note lifecycle of its own.  On microKORG2 the
  wrapper asks for `set_env_bypass(1)` and the shim holds the envelope open;
  on drumlogue and v1 the envelope runs.  This is the same split as the
  integer modules.
- **Pitch.** If the patch has an `r ts_freq`, define `TS_HV_RX_TS_FREQ` and the
  shim drives it with a frequency in hertz derived from the note and pitch
  bend.  `ts_freq` is a receiver, not a knob: do not also mark it `@hv_param`,
  or the note pitch will overwrite the knob.  A tune knob belongs on its own
  receiver, as in `pdwave` (`r tune @hv_param ...`), and the shim re-sends the
  pitch after a parameter change so the knob is heard on a held note.  If the
  patch declares `ts_note` instead, define `TS_HV_RX_TS_NOTE` and the shim
  sends the fractional note number.
- **`notein`.** Define `TS_HV_RX_TS_NOTEIN 0x67E37CA3u` (hvcc's fixed hash for
  its internal `__hv_notein`) and the shim sends `[pitch, velocity, 0]` on
  note-on and `[pitch, 0, 0]` on note-off.  The patch then takes pitch from
  `notein`/`mtof` and needs no `ts_freq`; `modules/pdnote` is the example.
- **Optional receivers.** `TS_HV_RX_TS_GATE`, `_VEL`, `_PRESSURE`,
  `_AFTERTOUCH`, `_TEMPO`, `_BYPASS` are wired only when defined.
- **Parameter retry.** Heavy's input queue can refuse a send; the shim keeps
  the parameter dirty and retries on the next block instead of dropping it.

## Caveats

These are properties of running a Heavy context inside this ABI, not bugs to
be discovered later:

- **Single instance.** The arena and scratch buffers are module-global, so one
  loadable module has one instance.  The compiled wrappers make one; a host
  that wants several copies of the same `.synthmodule` needs a change here.
- **Float inside.** The rest of the framework is integer-core, no-libc.  hvcc
  output is float and needs `wrap/hvcc/ts_hv_math.h`, a small approximate libm.
  It is freestanding and links without libm, but it is not bit-identical to
  the host's.  A patch that leans on `cosf`/`powf` will sound close, not exact.
- **Mono, no audio input.** The ABI has no input and `tshost`/the wrappers
  render mono Q15.  A patch with `adc~` or more than one `dac~` channel is
  rejected by `init` rather than overrunning the scratch buffer.
- **Memory is fixed at build time.** `TS_HV_POOL_BYTES` per voice must cover
  `hv_getSize()` plus the message pool.  A patch that outgrows it fails `init`
  (the arena flags the failure); raise the number, which costs `.bss` in every
  copy of the module.
- **Size.** hvcc modules build with `-Os`, LTO and `-Wl,--gc-sections`, which
  is the combination Boochow's logue SDK generators use: without it the
  generated C++ keeps runtime a patch never reaches.  On armhf, `pdwave` is
  about 17.7 KB stripped (13.9 KB of text) rather than 26 KB.  A bare `osc~`
  unit built the other way is ~12.7 KB, the remainder here being the voice
  shim, the ABI pitch table and a self-contained libc; `.bss` is the static
  arena, not file size.  `-mthumb` would save another ~4 KB, but the SDK's
  drumlogue toolchain builds ARM, so it is left alone.
- **logue SDK v1** allows six parameters and 32 KB per unit, and that 32 KB
  counts code, constants, variables, heap and stack.  hvcc modules build there
  with the same `-Os`/LTO/`--gc-sections` recipe as the drumlogue: `pdwave`
  takes 12,220 bytes of the payload and 12,832 bytes of `.bss`, `pdnote`
  13,524 and 12,832.  Both fit, but a large patch will not; the static arena
  is the first thing to shrink.
- **logue SDK v2** names four devices.  `drumlogue` (Cortex-A7, armhf) and
  `microKORG2` (Cortex-A7, armhf) are wrapped here as `wrap/drumlogue` and
  `wrap/microkorg2`, each compiled as a unit around one module, and the
  armhf `.synthmodule` also runs in `tshost_*`.  `NTS-1 mkII` (Cortex-M7) is
  wrapped as `wrap/nts1mk2` and built by the SDK's own `nts-1_mkii` Makefile in
  its container (`make nts1mk2 MODULE=pdwave`): `pdwave` is 18,336 bytes
  stripped with 13,590 of text, `pdnote` 21,424 and 16,704, both under 32 KB.
  LTO is left off there, because the SDK notes it breaks the PLT code a shared
  unit needs; `--gc-sections` does the trimming, and hiding everything but the
  unit's entry points and header keeps the generated C++ names out of the
  dynamic symbol table.  NTS-3 is the remaining SDK 2.0 device and has its own
  target makefile; this tree has no wrapper for it.
- **Cross toolchains.** The C++ context needs a C++ cross compiler:
  `arm-linux-gnueabihf-g++` and `aarch64-linux-gnu-g++`, named by
  `ARMHF_CXX` / `A64_CXX` if not on `PATH`.  A C-only cross toolchain cannot
  build an hvcc module.
- **ARM loader.** `tshost_drumlogue` does not use `dlopen`: its loader applies
  only `R_ARM_RELATIVE` and has no dependency resolution.  An hvcc module is
  therefore linked with `-Wl,-Bsymbolic` and defines `raise()` in
  `ts_hv_libc.c`, so the C++ link's own `operator delete` and libgcc's
  divide-by-zero helper do not leave `JUMP_SLOT`, `GLOB_DAT` or undefined
  dynamic symbols behind.  A module that still has them is skipped by the scan
  and never appears in the unit's list.  A `.synthmodule`'s name carries its
  architecture (`-armhf`, `-aarch64`, or the desktop's `-x86_64`); the loader
  also checks the ELF class and machine, so a file copied to the wrong
  instrument is refused with "not a 32-bit little-endian object" rather than
  run.  Build the armhf one for the drumlogue or microKORG2.
- **Generated code is ignored.** `modules/<name>/hv/` is in `.gitignore` and is
  regenerated by `tools/hvcc-module.sh`; run that after cloning and whenever
  `patch.pd` changes.  Do not hand-edit the output, and do not expect a build
  from a clean checkout to work before the generator has run.

The native build, the generic checks, the readout strings and `tshost` audio
are exercised by `make MODULE=pdwave host check strcheck` and the same command
for `pdnote`.  Cross artifacts use the same rules as the integer modules but
need the cross C++ compilers above.
