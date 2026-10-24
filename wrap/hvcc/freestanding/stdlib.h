/*
 * freestanding headers for the hvcc runtime.
 *
 * These shadow the C library's headers only for the hvcc module's own
 * translation units (-isystem wrap/hvcc/freestanding).  The shim and the
 * generated Heavy code get declarations they can link without libc; the
 * definitions live in ts_hv_libc.c and the arena.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_FREESTANDING_STDLIB_H
#define TS_FREESTANDING_STDLIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
void free(void *p);
void *aligned_alloc(size_t align, size_t n);
void *memalign(size_t align, size_t n);
void abort(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif /* TS_FREESTANDING_STDLIB_H */
