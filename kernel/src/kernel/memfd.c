/* memfd — see memfd.h. */
#include "kernel/memfd.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/uspace.h"

#define PAGE_BYTES 4096u
#define MAX_BYTES (1ull << 30) /* as kernel/shmem.c: its table is one allocation */
#define MFD_CLOEXEC 1u
#define MFD_EXEC 0x10u /* it may be executed: nothing here runs a file without a path */

struct memfd {
    uint64_t size;
    uint32_t room;  /* pages that the table has a place for */
    phys_t *frame;  /* 0: never touched, and reads as zeroes */
};

static uint32_t pages_of(uint64_t bytes) {
    return (uint32_t)((bytes + PAGE_BYTES - 1u) / PAGE_BYTES);
}

/* ── its size ───────────────────────────────────────────────────────────── */

static int grow_table(struct memfd *m, uint32_t pages) {
    uint32_t room = pages > m->room * 2u || m->room * 2u > MAX_BYTES / PAGE_BYTES ? pages : m->room * 2u;
    phys_t *bigger;
    if (pages <= m->room) {
        return KERR_OK;
    }
    bigger = kzalloc((uint32_t)(room * sizeof bigger[0]));
    if (bigger == NULL) {
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; i < m->room; i++) {
        bigger[i] = m->frame[i];
    }
    kfree(m->frame);
    m->frame = bigger;
    m->room = room;
    return KERR_OK;
}

/* What lies past the end is gone: growing again finds zeroes there. */
static void cut(struct memfd *m, uint64_t bytes) {
    uint32_t inside = (uint32_t)(bytes % PAGE_BYTES), last = (uint32_t)(bytes / PAGE_BYTES);
    for (uint32_t i = pages_of(bytes); i < m->room; i++) {
        if (m->frame[i] != 0) {
            (void)mem_free_pages(m->frame[i], 1);
            m->frame[i] = 0;
        }
    }
    if (inside != 0 && last < m->room && m->frame[last] != 0) {
        uint8_t *page = mmu_phys_to_virt(m->frame[last]);
        for (uint32_t i = inside; i < PAGE_BYTES; i++) {
            page[i] = 0;
        }
    }
}

static int memfd_truncate(struct file *f, uint64_t bytes) {
    struct memfd *m = f->priv;
    int rc = bytes > MAX_BYTES ? KERR_FBIG : grow_table(m, pages_of(bytes));
    if (rc != KERR_OK) {
        return rc;
    }
    if (bytes < m->size) {
        cut(m, bytes);
    }
    m->size = bytes;
    return KERR_OK;
}

static uint64_t memfd_size(struct file *f) {
    const struct memfd *m = f->priv;
    return m->size;
}

/* ── its bytes ──────────────────────────────────────────────────────────── */

static int32_t memfd_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    struct memfd *m = f->priv;
    uint64_t i = offset / PAGE_BYTES;
    if (offset % PAGE_BYTES != 0 || offset >= m->size) {
        return KERR_INVAL;
    }
    if (m->frame[i] == 0) {
        int rc = mem_alloc_zeroed_user_page(&m->frame[i]);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    *phys = m->frame[i];
    return KERR_OK;
}

/* Moves n bytes of one page. The copy may sleep, and the file may be cut
 * meanwhile: the share keeps the page until it is done. */
static int move_in_page(struct file *f, virt_t user, uint32_t n, uint64_t at, bool writing) {
    phys_t phys = 0;
    uint8_t *bytes;
    int rc = memfd_map_page(f, at - at % PAGE_BYTES, &phys);
    rc = rc != KERR_OK ? rc : mem_share_page(phys);
    if (rc != KERR_OK) {
        return rc;
    }
    bytes = (uint8_t *)mmu_phys_to_virt(phys) + at % PAGE_BYTES;
    rc = writing ? uspace_copy_in(bytes, user, n) : uspace_copy_out(user, bytes, n);
    (void)mem_free_pages(phys, 1);
    return rc;
}

/* How far it got, or the error when that is nowhere. */
static int32_t move(struct file *f, virt_t user, uint32_t n, uint64_t at, bool writing) {
    uint32_t done = 0;
    while (done < n) {
        uint32_t left_in_page = PAGE_BYTES - (uint32_t)((at + done) % PAGE_BYTES);
        uint32_t piece = n - done < left_in_page ? n - done : left_in_page;
        int rc = move_in_page(f, user + done, piece, at + done, writing);
        if (rc != KERR_OK) {
            return done != 0 ? (int32_t)done : rc;
        }
        done += piece;
    }
    return (int32_t)done;
}

static int32_t memfd_pread(struct file *f, void *buf, uint32_t n, uint64_t off) {
    const struct memfd *m = f->priv;
    uint64_t left = off >= m->size ? 0 : m->size - off;
    return move(f, (virt_t)(uintptr_t)buf, n < left ? n : (uint32_t)left, off, false);
}

static int32_t memfd_pwrite(struct file *f, const void *buf, uint32_t n, uint64_t off) {
    const struct memfd *m = f->priv;
    if (off > MAX_BYTES || n > MAX_BYTES - off) {
        return KERR_FBIG;
    }
    if (off + n > m->size) {
        int rc = memfd_truncate(f, off + n);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    return move(f, (virt_t)(uintptr_t)buf, n, off, true);
}

static int32_t memfd_read(struct file *f, void *buf, uint32_t n) {
    int32_t got = memfd_pread(f, buf, n, f->pos);
    f->pos += got > 0 ? (uint64_t)got : 0;
    return got;
}

static int32_t memfd_write(struct file *f, const void *buf, uint32_t n) {
    int32_t put = memfd_pwrite(f, buf, n, f->pos);
    f->pos += put > 0 ? (uint64_t)put : 0;
    return put;
}

/* ── its life ───────────────────────────────────────────────────────────── */

static void memfd_release(struct file *f) {
    struct memfd *m = f->priv;
    cut(m, 0);
    kfree(m->frame);
    kfree(m);
}

static const struct file_ops memfd_ops = {
    .kind = "/memfd: (deleted)",
    .read = memfd_read,
    .write = memfd_write,
    .release = memfd_release,
    .pread = memfd_pread,
    .pwrite = memfd_pwrite,
    .map_page = memfd_map_page,
    .size = memfd_size,
    .truncate = memfd_truncate,
};

int memfd_open(uint32_t flags) {
    struct memfd *m;
    struct file *f;
    int fd;
    if ((flags & ~(MFD_CLOEXEC | MFD_EXEC)) != 0) {
        return KERR_INVAL;
    }
    m = kzalloc(sizeof *m);
    f = m == NULL ? NULL : file_new(&memfd_ops, m, O_RDWR);
    if (f == NULL) {
        kfree(m);
        return KERR_NOMEM;
    }
    fd = fd_install(f);
    if (fd >= 0 && (flags & MFD_CLOEXEC) != 0) {
        fd_set_cloexec(fd, true);
    }
    return fd;
}
