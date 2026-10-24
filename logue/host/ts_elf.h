/*
 * ts_elf.h - load a .synthmodule from the filesystem at runtime.
 *
 * This is the part of the logue host unit that makes a module a *file* rather
 * than something compiled in: the unit scans /Programs, reads each module's
 * own name and parameter table out of the file, and loads the chosen one when
 * the UNIT knob lands on it.
 *
 * A tinysynth module is an ELF32 ARM shared object with no DT_NEEDED and no
 * undefined symbols, so the loader is small: copy the PT_LOAD segments into one
 * anonymous mapping, apply the R_ARM_RELATIVE relocations, and look ts_module
 * up in .dynsym.  There is no dependency resolution because there is nothing
 * to resolve.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_ELF_H
#define TS_ELF_H

#include <stdint.h>

typedef struct ts_elf ts_elf_t;

/* Load `path`.  Returns NULL and leaves ts_elf_error() set on anything that is
 * not a 32-bit little-endian ARM hard-float PIE this loader can relocate. */
ts_elf_t *ts_elf_open(const char *path);

/* Address of a dynamic symbol, or NULL.  The pointer is into the mapping and
 * lives until ts_elf_close(). */
void *ts_elf_sym(const ts_elf_t *img, const char *name);

/* Unmap the image.  Nothing may be called through it afterwards. */
void ts_elf_close(ts_elf_t *img);

/* The last failure, for a log line; never NULL. */
const char *ts_elf_error(void);

#endif /* TS_ELF_H */
