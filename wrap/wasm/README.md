# wasm32 modules

`make wasm MODULE=<name>` builds `build/<name>/wasm/<name>-wasm.wasm` from the
same module source as the native `.synthmodule`.  This is an optional portable
format, not a replacement for the native builds used by the instruments.

The file has no imports and needs no WASI, libc or allocator:

```
memory
ts_wasm_info_ptr
ts_wasm_init
ts_wasm_reset
ts_wasm_render
ts_wasm_set_param / ts_wasm_get_param
ts_wasm_note_on / ts_wasm_note_off / ts_wasm_all_notes_off
ts_wasm_voice_on / ts_wasm_voice_off / ts_wasm_voice_pitch
ts_wasm_pitch_bend / ts_wasm_channel_pressure / ts_wasm_aftertouch
ts_wasm_gate_on / ts_wasm_gate_off
ts_wasm_set_tempo / ts_wasm_set_env_bypass
ts_wasm_param_str
```

`ts_wasm_info_ptr()` returns the linear-memory offset of a `ts_wasm_info_t`.
It is a pointer-free projection of `ts_module_t`: the magic, ABI version,
name, parameter table, instance size and Q15 audio buffer.  A host validates
every offset before following it.  `init` applies every declared default.

One wasm instance is one module instance.  A host that wants two modules
instantiates the file twice; the adapter's state is static and per-instance,
and hvcc modules are single-instance for the same reason their native shim is.

## Building

The adapter needs clang with a wasm32 target and wasm-ld:

```sh
make wasm MODULE=tiny

# or point at another wasm-capable clang
make wasm MODULE=tiny WASM_CC=/opt/emsdk/upstream/bin/clang \
                     WASM_CXX=/opt/emsdk/upstream/bin/clang++
```

The Makefile picks `/opt/emsdk/upstream/bin/clang` if it exists and otherwise
falls back to `clang` on `PATH`.  The Emscripten SDK's `upstream/bin` is
enough; no Emscripten runtime or JS glue is used.  `emcc` is not required.

The build disables reference types (`-mno-reference-types`) and the overlong
`call_indirect` table-index encoding (`-mno-call-indirect-overlong`).  The
first keeps the file to the import-free MVP shape; the second is what older
WAMR builds require when a C++ module uses indirect calls.  hvcc modules also
get shadow `atomic` and `new` headers from `wrap/wasm/freestanding`; the
native builds keep libstdc++'s versions.

## Running

`host/tshost_wasm.c` embeds WAMR and takes the same options as `tshost`:

```sh
make wasmhost MODULE=tiny \
    WAMR_DIR=/path/to/wasm-micro-runtime \
    WAMR_LIB=/path/to/libvmlib.a
./build/tiny/host/tshost_wasm build/tiny/wasm/tiny-wasm.wasm --list
./build/tiny/host/tshost_wasm build/tiny/wasm/tiny-wasm.wasm \
    --out out.wav --seconds 2
```

The WAMR library must be built with the fast interpreter (or another mode
WAMR offers) and without WASI; the module declares no imports.

## Expected agreement

`tiny` and `drums` are integer modules and rendered byte-identical WAVs to
the native `.synthmodule` in the comparison runs.  `pdwave` and `pdnote` are
float hvcc modules and differed by at most 1 LSB on a few samples, with the
same peak and RMS; that is optimizer/code-generation difference, not a
different DSP.
