/*
 * ts_hv_libc.c - the libc surface the generated Heavy code uses.
 *
 * Compiled with -fno-builtin so a memcpy here cannot be turned into a call to
 * itself.  This is not a general C library: it is the handful of functions
 * Heavy reaches for, and the arena behind malloc.  Build it with
 * -fno-stack-protector; there is no __stack_chk_fail on the other side.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stddef.h>
#include <stdint.h>

#include "ts_hv_arena.h"
#include "freestanding/stdio.h"

/* ------------------------------------------------------------ allocator */

void *malloc(size_t n) { return ts_hv_arena_alloc(n); }
void *realloc(void *p, size_t n) { return ts_hv_arena_realloc(p, n); }
void free(void *p) { (void)p; }

void *calloc(size_t n, size_t size) {
    size_t total = n * size;
    unsigned char *p;
    size_t i;
    if (size != 0u && total / size != n) return (void *)0;
    p = (unsigned char *)ts_hv_arena_alloc(total);
    if (!p) return (void *)0;
    for (i = 0; i < total; i++) p[i] = 0;
    return p;
}

void *aligned_alloc(size_t align, size_t n) {
    (void)align;
    return ts_hv_arena_alloc(n);
}

void *memalign(size_t align, size_t n) {
    (void)align;
    return ts_hv_arena_alloc(n);
}

void abort(void) {
    for (;;) { }
}

/* libgcc's ARM divide-by-zero helper (__aeabi_idiv0, pulled in with -lgcc)
 * calls raise(SIGFPE).  An hvcc module has no signal machinery and must not
 * leave an undefined dynamic symbol, so the handler returns and the helper
 * carries on with its result.
 *
 * Keep a default-visibility definition when -flto is used: LTO cannot see
 * libgcc's archive member and would otherwise internalise (and drop) this
 * hidden symbol before that member's reference to raise is resolved. */
__attribute__((used, visibility("default"))) int raise(int sig) {
    (void)sig;
    return 0;
}

/* -------------------------------------------------------------- strings */

void *memcpy(void *dst, const void *src, size_t n) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    while (n--) {
        if (*x != *y) return (int)*x - (int)*y;
        x++;
        y++;
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (n == 0u) return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++) != '\0') { }
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    while (i < n && src[i]) { dst[i] = src[i]; i++; }
    while (i < n) { dst[i] = '\0'; i++; }
    return dst;
}

/* ---------------------------------------------------------------- stdio */

struct ts_hv_file { int unused; };
FILE *stderr = (FILE *)0;

int printf(const char *format, ...) { (void)format; return 0; }
int fprintf(FILE *stream, const char *format, ...) {
    (void)stream; (void)format; return 0;
}
int snprintf(char *str, size_t size, const char *format, ...) {
    (void)str; (void)size; (void)format; return 0;
}
int vsnprintf(char *str, size_t size, const char *format, va_list ap) {
    (void)str; (void)size; (void)format; (void)ap; return 0;
}
int puts(const char *s) { (void)s; return 0; }
