/*
 * See stdlib.h in this directory: these headers exist only for the hvcc
 * module's translation units, which are built without libc.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_FREESTANDING_STDIO_H
#define TS_FREESTANDING_STDIO_H

#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ts_hv_file FILE;
extern FILE *stderr;

int printf(const char *format, ...);
int fprintf(FILE *stream, const char *format, ...);
int snprintf(char *str, size_t size, const char *format, ...);
int vsnprintf(char *str, size_t size, const char *format, va_list ap);
int puts(const char *s);

#ifdef __cplusplus
}
#endif

#endif /* TS_FREESTANDING_STDIO_H */
