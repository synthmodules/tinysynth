/*
 * ts_hv_arena.h - the fixed arena a freestanding hvcc module allocates from.
 *
 * Heavy creates its context with hv_malloc().  A .synthmodule has no malloc
 * and no libc, so the module binds an arena before creating its contexts and
 * the freestanding malloc/realloc definitions allocate from it.  There is no
 * free: the arena is reset as a whole when the module re-initialises, which
 * is the only lifetime an hvcc context has here.  Reallocation copies, so a
 * table that grows during construction works; a table that grows on the audio
 * thread can still exhaust the arena and is a design error.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_HV_ARENA_H
#define TS_HV_ARENA_H

#include <stddef.h>

/* Bind the storage the next allocations come from.  The module owns it. */
void ts_hv_arena_bind(void *base, size_t size);
void ts_hv_arena_reset(void);
size_t ts_hv_arena_used(void);
/* 1 if an allocation since the last reset did not fit. */
int ts_hv_arena_failed(void);

void *ts_hv_arena_alloc(size_t n);
void *ts_hv_arena_realloc(void *p, size_t n);

#endif /* TS_HV_ARENA_H */
