#ifndef TS_ELF_PICO_H
#define TS_ELF_PICO_H

#include <stdint.h>

typedef struct ts_elf ts_elf_t;

/* Load an embedded .synthmodule into the Pico's arena. NULL on failure,
 * with ts_elf_error() set. */
ts_elf_t *ts_elf_pico_load(const uint8_t *file, uint32_t len);

void *ts_elf_sym(const ts_elf_t *img, const char *name);

void ts_elf_close(ts_elf_t *img);

const char *ts_elf_error(void);

#endif
