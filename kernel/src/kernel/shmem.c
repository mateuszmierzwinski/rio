/* shmem — see shmem.h. */
#include "kernel/shmem.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/errno.h"
#include "kernel/mem.h"

#define PAGE_BYTES 4096u
/* 1 GiB an object: its table of frames is one allocation, 2 MiB at most. */
#define SHMEM_MAX_PAGES (1u << 18)

struct shmem {
    uint32_t pages;
    phys_t frame[]; /* 0: never touched */
};

static void zero_page(phys_t at) {
    volatile uint64_t *to = mmu_phys_to_virt(at);
    for (uint32_t i = 0; i < PAGE_BYTES / sizeof *to; i++) {
        to[i] = 0;
    }
}

/* The frame behind a page, made on its first use. The object keeps its own
 * hold on it: a mapping adds a share and gives only that back. */
static int32_t shmem_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    struct shmem *s = f->priv;
    uint64_t i = offset / PAGE_BYTES;
    if (offset % PAGE_BYTES != 0 || i >= s->pages) {
        return KERR_INVAL;
    }
    if (s->frame[i] == 0) {
        phys_t fresh = 0;
        int rc = mem_alloc_user_pages(1, 1, &fresh);
        if (rc != KERR_OK) {
            return rc;
        }
        zero_page(fresh);
        s->frame[i] = fresh;
    }
    *phys = s->frame[i];
    return KERR_OK;
}

static void shmem_release(struct file *f) {
    struct shmem *s = f->priv;
    for (uint32_t i = 0; i < s->pages; i++) {
        if (s->frame[i] != 0) {
            (void)mem_free_pages(s->frame[i], 1);
        }
    }
    kfree(s);
}

static const struct file_ops shmem_ops = {
    .kind = "/dev/zero (deleted)", /* what Linux calls one in /proc */
    .release = shmem_release,
    .map_page = shmem_map_page,
};

int shmem_new(uint64_t bytes, struct file **out) {
    uint64_t pages = bytes / PAGE_BYTES + (bytes % PAGE_BYTES != 0 ? 1u : 0u);
    struct shmem *s;
    if (pages == 0 || pages > SHMEM_MAX_PAGES) {
        return pages == 0 ? KERR_INVAL : KERR_NOMEM;
    }
    s = kzalloc((uint32_t)(sizeof *s + pages * sizeof s->frame[0]));
    if (s == NULL) {
        return KERR_NOMEM;
    }
    s->pages = (uint32_t)pages;
    *out = file_new(&shmem_ops, s, O_RDWR);
    if (*out == NULL) {
        kfree(s);
        return KERR_NOMEM;
    }
    return KERR_OK;
}
