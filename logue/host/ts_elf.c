/*
 * ts_elf.c - minimal ELF32 ARM loader for .synthmodule files.
 *
 * Why not dlopen(): libdl's presence on the instruments is not something a
 * unit can assume, and a module has no dependencies for a dynamic linker to
 * bring in.  regine's rgnthost_drumlogue has shown on hardware that the
 * drumlogue permits the PROT_READ|PROT_WRITE|PROT_EXEC anonymous mapping this
 * needs, and that is the whole requirement.
 *
 * No <elf.h>: these are nine structures, and the device toolchain is old
 * enough that it is worth not asking.  The definitions below are ELF32 with
 * little-endian fields on an ARM, which is what a module is.
 *
 * Everything here runs at unit_init (while scanning /Programs) and when the
 * UNIT knob changes -- never in the audio callback.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include "ts_elf.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------- ELF types -- */

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} th_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} th_phdr_t;

typedef struct {
    uint32_t d_tag;
    uint32_t d_val;
} th_dyn_t;

typedef struct {
    uint32_t r_offset;
    uint32_t r_info;
} th_rel_t;

typedef struct {
    uint32_t st_name;
    uint32_t st_value;
    uint32_t st_size;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
} th_sym_t;

/* The structures are read straight out of the mapping, so their size is the
 * ABI, not an implementation detail. */
typedef char th_ehdr_size_check[(sizeof(th_ehdr_t) == 52) ? 1 : -1];
typedef char th_phdr_size_check[(sizeof(th_phdr_t) == 32) ? 1 : -1];
typedef char th_dyn_size_check[(sizeof(th_dyn_t) == 8) ? 1 : -1];
typedef char th_rel_size_check[(sizeof(th_rel_t) == 8) ? 1 : -1];
typedef char th_sym_size_check[(sizeof(th_sym_t) == 16) ? 1 : -1];

enum {
    TH_ET_DYN = 3,
    TH_EM_ARM = 40,
    TH_PT_LOAD = 1,
    TH_PT_DYNAMIC = 2,

    TH_DT_NULL = 0,
    TH_DT_HASH = 4,
    TH_DT_STRTAB = 5,
    TH_DT_SYMTAB = 6,
    TH_DT_STRSZ = 10,
    TH_DT_SYMENT = 11,
    TH_DT_REL = 17,
    TH_DT_RELSZ = 18,
    TH_DT_RELENT = 19,
    TH_DT_GNU_HASH = 0x6ffffef5u,

    TH_R_ARM_NONE = 0,
    TH_R_ARM_RELATIVE = 23,

    /* EF_ARM_ABI_FLOAT_HARD: the module must use the same float ABI as the
     * instrument, or a float argument would travel in the wrong registers. */
    TH_EF_ARM_ABI_FLOAT_HARD = 0x00000400u
};

/* A module is tens of kilobytes; a mapping this large is already not one. */
#define TH_MAX_FILE_BYTES (4u * 1024u * 1024u)

/* No dynamic symbol table in a module is anywhere near this, and a corrupt
 * hash chain has to stop somewhere. */
#define TH_MAX_SYMS 65536u

/* ---------------------------------------------------------------- image --- */

struct ts_elf {
    void       *map;
    uint32_t    map_size;
    uint32_t    bias;           /* address of vaddr 0 (map - min_vaddr) */
    const th_sym_t *symtab;
    uint32_t    nsyms;
    const char *strtab;
    uint32_t    strsz;
    const uint32_t *bucket;     /* SysV hash, or NULL */
    uint32_t    nbucket;
    const uint32_t *chain;
    const uint32_t *gnu;        /* GNU hash header, or NULL */
};

static char s_err[96] = "no error";

static void th_err(const char *what) {
    snprintf(s_err, sizeof s_err, "%s", what);
}

const char *ts_elf_error(void) {
    return s_err;
}

/* ------------------------------------------------------------ file input -- */

static uint8_t *read_file(const char *path, uint32_t *size_out) {
    struct stat st;
    uint8_t *buf;
    uint32_t done = 0;
    int fd;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        th_err("cannot open file");
        return NULL;
    }
    if (fstat(fd, &st) != 0 || st.st_size <= 0 ||
        (uint32_t)st.st_size > TH_MAX_FILE_BYTES) {
        close(fd);
        th_err("not a module-sized file");
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)st.st_size);
    if (!buf) {
        close(fd);
        th_err("out of memory reading file");
        return NULL;
    }
    while (done < (uint32_t)st.st_size) {
        ssize_t n = read(fd, buf + done, (size_t)st.st_size - done);
        if (n <= 0) {
            free(buf);
            close(fd);
            th_err("short read");
            return NULL;
        }
        done += (uint32_t)n;
    }
    close(fd);
    *size_out = done;
    return buf;
}

/* ------------------------------------------------------- symbol hashing -- */

/* The GNU hash, which is what a shared object built by the SDK's toolchain
 * carries: h = 5381, h = h * 33 + c. */
static uint32_t gnu_hash(const char *name) {
    uint32_t h = 5381u;
    const uint8_t *p = (const uint8_t *)name;

    while (*p) h = (h << 5) + h + *p++;
    return h;
}

static const th_sym_t *find_sym(const ts_elf_t *img, const char *name) {
    uint32_t idx;

    if (img->gnu) {
        const uint32_t *hdr = img->gnu;
        uint32_t nbuckets = hdr[0];
        uint32_t symoffset = hdr[1];
        uint32_t bloom_size = hdr[2];
        uint32_t bloom_shift = hdr[3];
        const uint32_t *bloom = hdr + 4;
        const uint32_t *buckets = bloom + bloom_size;
        const uint32_t *chain = buckets + nbuckets;
        uint32_t h, word, mask;

        if (nbuckets == 0u || bloom_size == 0u) return NULL;
        h = gnu_hash(name);
        word = bloom[(h / 32u) % bloom_size];
        mask = (1u << (h % 32u)) | (1u << ((h >> bloom_shift) % 32u));
        if ((word & mask) != mask) return NULL;

        idx = buckets[h % nbuckets];
        if (idx < symoffset) return NULL;
        /* chain[] starts at symoffset; a chain entry with the low bit set ends
         * its bucket.  idx is bounded by the nsyms computed at load time. */
        while (idx < img->nsyms) {
            uint32_t ch = chain[idx - symoffset];
            if ((ch | 1u) == (h | 1u)) {
                const th_sym_t *s = &img->symtab[idx];
                if (s->st_name < img->strsz &&
                    strcmp(img->strtab + s->st_name, name) == 0)
                    return s;
            }
            if (ch & 1u) break;
            idx++;
        }
        return NULL;
    }

    if (img->bucket && img->chain) {
        /* SysV hash: the fallback for a linker that did not emit GNU hash. */
        const char *p;
        uint32_t h = 0u, i;

        for (p = name; *p; p++) {
            uint32_t g;
            h = (h << 4) + (uint8_t)*p;
            g = h & 0xf0000000u;
            if (g) h ^= g >> 24;
            h &= ~g;
        }
        for (i = img->bucket[h % img->nbucket]; i != 0u && i < img->nsyms;
             i = img->chain[i]) {
            const th_sym_t *s = &img->symtab[i];
            if (s->st_name < img->strsz &&
                strcmp(img->strtab + s->st_name, name) == 0)
                return s;
        }
    }
    return NULL;
}

/* ----------------------------------------------------------- relocation -- */

/* Apply the dynamic relocations.  A tinysynth module only has R_ARM_RELATIVE
 * (its own static pointers, rebased); anything else means it was linked in a
 * way this loader does not implement, and refusing it by name beats running
 * an image whose addresses were never fixed up. */
static int relocate(ts_elf_t *img, uint32_t rel_vaddr, uint32_t rel_size) {
    const th_rel_t *rel;
    uint32_t i, count;

    if (rel_size == 0u) return 1;
    if (rel_vaddr == 0u || (rel_size % sizeof(th_rel_t)) != 0u) {
        th_err("bad relocation table");
        return 0;
    }
    rel = (const th_rel_t *)(uintptr_t)(img->bias + rel_vaddr);
    count = rel_size / (uint32_t)sizeof(th_rel_t);

    for (i = 0; i < count; i++) {
        uint32_t type = rel[i].r_info & 0xffu;

        if (type == TH_R_ARM_NONE) continue;
        if (type != TH_R_ARM_RELATIVE) {
            th_err("module has a relocation this loader cannot apply");
            return 0;
        }
        {
            uint32_t *slot = (uint32_t *)(uintptr_t)(img->bias + rel[i].r_offset);
            *slot += img->bias;
        }
    }
    return 1;
}

/* ----------------------------------------------------------------- load -- */

static ts_elf_t *load(const uint8_t *file, uint32_t len) {
    const th_ehdr_t *eh = (const th_ehdr_t *)(const void *)file;
    const th_phdr_t *ph;
    ts_elf_t *img;
    uint32_t min_vaddr = 0xffffffffu, max_end = 0u;
    uint32_t dyn_vaddr = 0u, dyn_size = 0u;
    uint32_t i, page, map_size;
    int loads = 0;

    if (len < sizeof(th_ehdr_t) || memcmp(eh->e_ident, "\177ELF", 4) != 0) {
        th_err("not an ELF file");
        return NULL;
    }
    if (eh->e_ident[4] != 1 || eh->e_ident[5] != 1) {
        th_err("not a 32-bit little-endian object");
        return NULL;
    }
    if (eh->e_machine != TH_EM_ARM) {
        th_err("not an ARM object");
        return NULL;
    }
    if (eh->e_type != TH_ET_DYN) {
        th_err("not a position-independent object");
        return NULL;
    }
    if ((eh->e_flags & TH_EF_ARM_ABI_FLOAT_HARD) == 0u) {
        th_err("not a hard-float object");
        return NULL;
    }
    if (eh->e_phentsize != sizeof(th_phdr_t) || eh->e_phnum == 0u ||
        eh->e_phoff > len ||
        (uint32_t)eh->e_phnum * sizeof(th_phdr_t) > len - eh->e_phoff) {
        th_err("bad program headers");
        return NULL;
    }

    ph = (const th_phdr_t *)(const void *)(file + eh->e_phoff);
    for (i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == TH_PT_LOAD) {
            uint32_t end;
            if (ph[i].p_filesz > ph[i].p_memsz ||
                ph[i].p_offset > len ||
                ph[i].p_filesz > len - ph[i].p_offset) {
                th_err("segment reaches past the file");
                return NULL;
            }
            end = ph[i].p_vaddr + ph[i].p_memsz;
            if (end < ph[i].p_vaddr) {
                th_err("segment wraps the address space");
                return NULL;
            }
            if (ph[i].p_vaddr < min_vaddr) min_vaddr = ph[i].p_vaddr;
            if (end > max_end) max_end = end;
            loads++;
        } else if (ph[i].p_type == TH_PT_DYNAMIC) {
            dyn_vaddr = ph[i].p_vaddr;
            dyn_size = ph[i].p_memsz;
        }
    }
    if (loads == 0 || min_vaddr == 0xffffffffu || max_end <= min_vaddr) {
        th_err("no loadable segments");
        return NULL;
    }
    if (dyn_vaddr == 0u || dyn_size < sizeof(th_dyn_t)) {
        th_err("no dynamic section");
        return NULL;
    }

    page = (uint32_t)sysconf(_SC_PAGESIZE);
    if (page == 0u) page = 4096u;
    map_size = max_end - min_vaddr;
    map_size = (map_size + page - 1u) & ~(page - 1u);

    img = (ts_elf_t *)calloc(1, sizeof *img);
    if (!img) {
        th_err("out of memory");
        return NULL;
    }
    /* RWX, because the loader cannot know the kernel will let it tighten a
     * writable mapping afterwards and the module's read-only and read-write
     * segments can share a page.  The drumlogue has been shown to permit it
     * (rgnthost_drumlogue, on hardware). */
    img->map = mmap(NULL, map_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (img->map == MAP_FAILED) {
        free(img);
        th_err("the runtime does not permit an executable mapping");
        return NULL;
    }
    img->map_size = map_size;
    img->bias = (uint32_t)(uintptr_t)img->map - min_vaddr;

    for (i = 0; i < eh->e_phnum; i++) {
        uint8_t *dst;
        if (ph[i].p_type != TH_PT_LOAD) continue;
        dst = (uint8_t *)(uintptr_t)(img->bias + ph[i].p_vaddr);
        if (ph[i].p_filesz) memcpy(dst, file + ph[i].p_offset, ph[i].p_filesz);
        if (ph[i].p_memsz > ph[i].p_filesz)
            memset(dst + ph[i].p_filesz, 0, ph[i].p_memsz - ph[i].p_filesz);
    }

    /* The dynamic section, now at its relocated address. */
    {
        const th_dyn_t *dyn = (const th_dyn_t *)(uintptr_t)(img->bias + dyn_vaddr);
        uint32_t n = dyn_size / (uint32_t)sizeof(th_dyn_t);
        uint32_t rel = 0u, relsz = 0u;
        uint32_t hash = 0u, gnu = 0u, symtab = 0u, strtab = 0u;

        for (i = 0; i < n && dyn[i].d_tag != TH_DT_NULL; i++) {
            switch (dyn[i].d_tag) {
            case TH_DT_REL:     rel = dyn[i].d_val; break;
            case TH_DT_RELSZ:   relsz = dyn[i].d_val; break;
            case TH_DT_HASH:    hash = dyn[i].d_val; break;
            case TH_DT_GNU_HASH: gnu = dyn[i].d_val; break;
            case TH_DT_SYMTAB:  symtab = dyn[i].d_val; break;
            case TH_DT_STRTAB:  strtab = dyn[i].d_val; break;
            case TH_DT_STRSZ:   img->strsz = dyn[i].d_val; break;
            default: break;
            }
        }

        if (!relocate(img, rel, relsz)) {
            munmap(img->map, img->map_size);
            free(img);
            return NULL;
        }

        if (symtab == 0u || strtab == 0u || img->strsz == 0u) {
            th_err("module has no dynamic symbol table");
            munmap(img->map, img->map_size);
            free(img);
            return NULL;
        }
        img->symtab = (const th_sym_t *)(uintptr_t)(img->bias + symtab);
        img->strtab = (const char *)(uintptr_t)(img->bias + strtab);

        if (hash != 0u) {
            const uint32_t *h = (const uint32_t *)(uintptr_t)(img->bias + hash);
            img->nbucket = h[0];
            img->nsyms = h[1];
            img->bucket = h + 2;
            img->chain = img->bucket + img->nbucket;
        } else if (gnu != 0u) {
            const uint32_t *h = (const uint32_t *)(uintptr_t)(img->bias + gnu);
            uint32_t nbuckets = h[0], symoffset = h[1], bloom_size = h[2];
            const uint32_t *buckets = h + 4 + bloom_size;
            const uint32_t *chain = buckets + nbuckets;
            uint32_t b, last = symoffset;

            if (nbuckets == 0u || bloom_size == 0u) {
                th_err("empty GNU hash table");
                munmap(img->map, img->map_size);
                free(img);
                return NULL;
            }
            /* The chain has no length tag, so nsyms is where the last bucket's
             * chain ends.  Taking the maximum keeps every bucket walkable. */
            for (b = 0; b < nbuckets; b++) {
                uint32_t idx = buckets[b];
                uint32_t steps = 0;

                if (idx == 0u) continue;
                if (idx < symoffset) {
                    th_err("bad GNU hash bucket");
                    munmap(img->map, img->map_size);
                    free(img);
                    return NULL;
                }
                for (;;) {
                    uint32_t ch;
                    if (steps++ > TH_MAX_SYMS) {
                        th_err("bad GNU hash chain");
                        munmap(img->map, img->map_size);
                        free(img);
                        return NULL;
                    }
                    ch = chain[idx - symoffset];
                    idx++;
                    if (ch & 1u) break;
                }
                if (idx > last) last = idx;
            }
            img->gnu = h;
            img->nsyms = last;
        } else {
            th_err("module has no symbol hash table");
            munmap(img->map, img->map_size);
            free(img);
            return NULL;
        }
    }

    /* Relocations have been written through the mapping; make sure the
     * instruction cache sees them.  qemu would not have noticed. */
    __builtin___clear_cache((char *)img->map,
                            (char *)img->map + img->map_size);
    return img;
}

ts_elf_t *ts_elf_open(const char *path) {
    uint8_t *file;
    uint32_t len = 0;
    ts_elf_t *img;

    if (!path) {
        th_err("no path");
        return NULL;
    }
    file = read_file(path, &len);
    if (!file) return NULL;
    img = load(file, len);
    free(file);
    return img;
}

void *ts_elf_sym(const ts_elf_t *img, const char *name) {
    const th_sym_t *s;

    if (!img || !name) return NULL;
    s = find_sym(img, name);
    if (!s || s->st_shndx == 0u) return NULL;
    return (void *)(uintptr_t)(img->bias + s->st_value);
}

void ts_elf_close(ts_elf_t *img) {
    if (!img) return;
    if (img->map && img->map != MAP_FAILED)
        munmap(img->map, img->map_size);
    free(img);
}
