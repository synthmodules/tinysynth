/*
 * ts_hv_arena.c - the bump allocator behind hvcc's malloc.
 *
 * Kept apart from ts_hv_libc.c so a host-side test can link the arena without
 * replacing the C library it is testing under: the test binary uses the host's
 * malloc, and the module (linked -nostdlib) uses ts_hv_libc.c, which calls into
 * this file.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stddef.h>

#include "ts_hv_arena.h"

#define TS_HV_ALIGN 8u

typedef union {
    struct { size_t size; size_t pad; } s;
    double align_double;
    void  *align_ptr;
} ts_hv_block_t;

static unsigned char *g_base;
static size_t g_size;
static size_t g_used;
static int    g_failed;

void ts_hv_arena_bind(void *base, size_t size) {
    g_base = (unsigned char *)base;
    g_size = size;
    g_used = 0;
    g_failed = 0;
}

void ts_hv_arena_reset(void) {
    g_used = 0;
    g_failed = 0;
}

size_t ts_hv_arena_used(void) { return g_used; }
int ts_hv_arena_failed(void) { return g_failed; }

void *ts_hv_arena_alloc(size_t n) {
    size_t need, rounded;
    ts_hv_block_t *b;

    if (!g_base) { g_failed = 1; return (void *)0; }
    rounded = (n + (TS_HV_ALIGN - 1u)) & ~(size_t)(TS_HV_ALIGN - 1u);
    if (rounded < n) { g_failed = 1; return (void *)0; }
    need = sizeof(ts_hv_block_t) + rounded;
    if (g_used + need > g_size) { g_failed = 1; return (void *)0; }

    b = (ts_hv_block_t *)(void *)(g_base + g_used);
    b->s.size = n;
    g_used += need;
    return (void *)(b + 1);
}

void *ts_hv_arena_realloc(void *p, size_t n) {
    size_t old;
    void *q;
    unsigned char *d, *s;
    size_t i;

    if (!p) return ts_hv_arena_alloc(n);
    old = ((ts_hv_block_t *)p)[-1].s.size;
    q = ts_hv_arena_alloc(n);
    if (!q) return (void *)0;
    d = (unsigned char *)q;
    s = (unsigned char *)p;
    for (i = 0; i < (old < n ? old : n); i++) d[i] = s[i];
    return q;
}
