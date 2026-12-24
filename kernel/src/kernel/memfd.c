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
#define MFD_ALLOW_SEALING 2u
#define MFD_NOEXEC_SEAL 8u
#define MFD_EXEC 0x10u /* it may be executed: nothing here runs a file without a path */
#define F_SEAL_SEAL 1u
#define F_SEAL_SHRINK 2u
#define F_SEAL_GROW 4u
#define F_SEAL_EXEC 0x20u
#define SEALS_KEPT (F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_EXEC)

struct memfd {
    uint32_t holders; /* the open descriptions of it: memfd_open's, and each reopening's */
    uint32_t seals;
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

/* Whether the seals let the file go from its size to `bytes`. */
static bool size_may_become(const struct memfd *m, uint64_t bytes) {
    return !((bytes < m->size && (m->seals & F_SEAL_SHRINK) != 0) ||
             (bytes > m->size && (m->seals & F_SEAL_GROW) != 0));
}

/* A description opened for reading alone (memfd_reopen) changes nothing:
 * not the bytes, not the size. */
static bool reads_only(const struct file *f) {
    return (f->flags & O_ACCMODE) == O_RDONLY;
}

static int memfd_truncate(struct file *f, uint64_t bytes) {
    struct memfd *m = f->priv;
    int rc;
    if (reads_only(f)) {
        return KERR_INVAL; /* ftruncate's answer for a descriptor not open for writing */
    }
    rc = bytes > MAX_BYTES ? KERR_FBIG : !size_may_become(m, bytes) ? KERR_PERM : grow_table(m, pages_of(bytes));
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
    if (reads_only(f)) {
        return KERR_BADF;
    }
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
    if (--m->holders != 0) {
        return; /* another description still has it */
    }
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

/* The seals a file is born with: none to add more to unless sealing is
 * allowed, and F_SEAL_EXEC for MFD_NOEXEC_SEAL (which allows sealing). */
static uint32_t seals_at_birth(uint32_t flags) {
    if ((flags & MFD_NOEXEC_SEAL) != 0) {
        return F_SEAL_EXEC;
    }
    return (flags & MFD_ALLOW_SEALING) != 0 ? 0u : F_SEAL_SEAL;
}

int memfd_open(uint32_t flags) {
    struct memfd *m;
    struct file *f;
    int fd;
    if ((flags & ~(MFD_CLOEXEC | MFD_ALLOW_SEALING | MFD_NOEXEC_SEAL | MFD_EXEC)) != 0 ||
        (flags & (MFD_NOEXEC_SEAL | MFD_EXEC)) == (MFD_NOEXEC_SEAL | MFD_EXEC)) {
        return KERR_INVAL;
    }
    m = kzalloc(sizeof *m);
    if (m != NULL) {
        m->seals = seals_at_birth(flags);
        m->holders = 1;
    }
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

static struct memfd *memfd_of(const struct file *f) {
    return f != NULL && f->ops == &memfd_ops ? f->priv : NULL;
}

int memfd_reopen(struct file *f, uint32_t flags) {
    struct memfd *m = memfd_of(f);
    struct file *again;
    int fd;
    if (m == NULL) {
        return KERR_NXIO;
    }
    again = file_new(&memfd_ops, m, flags & (O_ACCMODE | O_NONBLOCK | O_APPEND));
    if (again == NULL) {
        return KERR_NOMEM;
    }
    m->holders++; /* before the install: a refused one lets the file go, and with it this hold */
    if ((flags & O_TRUNC) != 0 && (flags & O_ACCMODE) != O_RDONLY) {
        (void)memfd_truncate(again, 0); /* a sealed size stays, as on Linux */
    }
    fd = fd_install(again);
    if (fd >= 0 && (flags & O_CLOEXEC) != 0) {
        fd_set_cloexec(fd, true);
    }
    return fd;
}

int memfd_add_seals(struct file *f, uint64_t seals) {
    struct memfd *m = memfd_of(f);
    if (m == NULL || (seals & ~(uint64_t)SEALS_KEPT) != 0) {
        return KERR_INVAL;
    }
    if ((m->seals & F_SEAL_SEAL) != 0 || (f->flags & O_ACCMODE) == O_RDONLY) {
        return KERR_PERM; /* sealed against seals, or a description that may not write */
    }
    m->seals |= (uint32_t)seals;
    return KERR_OK;
}

int memfd_get_seals(const struct file *f) {
    const struct memfd *m = memfd_of(f);
    return m == NULL ? KERR_INVAL : (int)m->seals;
}
