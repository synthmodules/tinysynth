/*
 * ts_wasm_module.h - a portable module behind the native ts_module_t.
 *
 * The file host's slot engine (ts_host.c) speaks ts_module_t.  A wasm module
 * does not have one -- its vtable is table indices and its strings are
 * linear-memory offsets -- so this adapter opens the wasm file, reads its
 * descriptor out of linear memory, and presents the same vtable with host
 * functions that call the module's exports.
 *
 * One ts_wasm_unit_t is one wasm instance, i.e. one module instance.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_WASM_MODULE_H
#define TS_WASM_MODULE_H

#include <stdint.h>

#include "tinysynth.h"

typedef struct ts_wasm_unit ts_wasm_unit_t;

/* Load and validate `path`, instantiate it and build the host vtable.
 * Returns NULL on any failure; ts_wasm_unit_error() says why. */
ts_wasm_unit_t *ts_wasm_unit_open(const char *path);

/* The vtable and the `self` to pass to it.  Both live until close. */
const ts_module_t *ts_wasm_unit_module(const ts_wasm_unit_t *unit);
void *ts_wasm_unit_instance(ts_wasm_unit_t *unit);

/* Uninstantiate and unload.  Nothing may be called through the vtable after
 * this returns. */
void ts_wasm_unit_close(ts_wasm_unit_t *unit);

/* The last failure, for a log line; never NULL. */
const char *ts_wasm_unit_error(void);

/* How many calls in a row have trapped in this instance (0 after a call that
 * did not).  Three of them stop the instance being called at all, so a debug
 * build logs this rather than being silently mute. */
unsigned ts_wasm_unit_failures(const ts_wasm_unit_t *unit);

#endif /* TS_WASM_MODULE_H */
