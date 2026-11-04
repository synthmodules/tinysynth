/*
 * wrap/tracker/platform_posix.c - the host test's platform.
 *
 * The device platform replaces this with FatFS, a reserved SDRAM arena and
 * the CMSIS cache operations; everything the host asks for is here in the
 * smallest form that lets the loader run under qemu-arm.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
/* -std=c99 turns these off; the host test is POSIX, not ISO C.  It has to be
 * set before the first system header, which the host header pulls in. */
#define _GNU_SOURCE

#include "platform_posix.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

/* glibc's readdir is not usable here.  On an ext4 directory with the b-tree
 * index, getdents64 hands out 64-bit directory cookies; under qemu-arm the
 * whole buffer is then dropped (qemu converts the legacy dirent for a 32-bit
 * guest and a cookie that does not fit ends the read).  The guest test would
 * find no modules on the developer's home filesystem and every module on
 * tmpfs.  Reading the records directly sidesteps the conversion, and it is
 * what the device platform does with FatFS anyway. */
struct linux_dirent64 {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[];
} __attribute__((packed));

typedef struct {
    int      fd;
    uint32_t len;
    uint32_t pos;
    char     buf[4096];
} posix_iter_t;

static int posix_dir_open(const char *dir, void **it) {
    posix_iter_t *p = (posix_iter_t *)calloc(1, sizeof *p);

    if (!p) return 0;
    p->fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (p->fd < 0) {
        free(p);
        return 0;
    }
    *it = p;
    return 1;
}

static const char *posix_dir_next(void *it) {
    posix_iter_t *p = (posix_iter_t *)it;

    for (;;) {
        while (p->pos < p->len) {
            const struct linux_dirent64 *d =
                (const struct linux_dirent64 *)(p->buf + p->pos);

            if (d->d_reclen < sizeof *d || p->pos + d->d_reclen > p->len) {
                p->len = p->pos = 0;
                return NULL;
            }
            p->pos += d->d_reclen;
            if (d->d_name[0] == '.')
                continue;
            return d->d_name;
        }
        {
            long n = syscall(SYS_getdents64, p->fd, p->buf, sizeof p->buf);

            if (n <= 0) return NULL;
            p->len = (uint32_t)n;
            p->pos = 0;
        }
    }
}

static void posix_dir_close(void *it) {
    posix_iter_t *p = (posix_iter_t *)it;

    if (!p) return;
    close(p->fd);
    free(p);
}

static void *posix_file_read(const char *path, uint32_t *size) {
    FILE *f;
    long len;
    void *buf;

    f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) <= 0 ||
        (unsigned long)len > (4u * 1024u * 1024u)) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    buf = malloc((size_t)len);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (uint32_t)len;
    return buf;
}

static void posix_file_free(void *buf) {
    free(buf);
}

static uint32_t round_page(uint32_t size) {
    long page = sysconf(_SC_PAGESIZE);

    if (page <= 0) page = 4096;
    return (size + (uint32_t)page - 1u) & ~((uint32_t)page - 1u);
}

static void *posix_exec_alloc(uint32_t size) {
    void *p;

    p = mmap(NULL, round_page(size), PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

static void posix_exec_free(void *p, uint32_t size) {
    if (p) munmap(p, round_page(size));
}

static void posix_cache_sync(void *p, uint32_t size) {
    __builtin___clear_cache((char *)p, (char *)p + size);
}

const ts_tracker_platform_t ts_tracker_platform_posix = {
    .dir_open   = posix_dir_open,
    .dir_next   = posix_dir_next,
    .dir_close  = posix_dir_close,
    .file_read  = posix_file_read,
    .file_free  = posix_file_free,
    .exec_alloc = posix_exec_alloc,
    .exec_free  = posix_exec_free,
    .cache_sync = posix_cache_sync,
    .require_thumb = 0,
};
