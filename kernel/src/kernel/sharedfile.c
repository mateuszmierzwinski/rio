/* sharedfile — see sharedfile.h. */
#include "kernel/sharedfile.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/fdobjects.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/xfsmount.h"

#define PAGE_BYTES 4096u
#define PATH_MAX_BYTES 512u

struct sharedfile {
    char path[PATH_MAX_BYTES];
    phys_t frame[SHAREDFILE_MAX_PAGES]; /* 0: not loaded */
    struct file *holder; /* the file mappings hold; its last reference ends the object */
    uint32_t users;      /* inside enter..leave or waiting to be: the object may not be freed */
    bool busy;   /* somebody loads or writes back, and may be asleep in it */
    bool dirty;  /* a mapping that may store was made since the last write-back */
    bool going;  /* the last mapping went: being written back and freed */
};

static struct sharedfile *objects[SHAREDFILE_MAX];
static uint32_t live; /* how many there are: every read and write of a file asks, and mostly there are none */
static uint64_t writebacks;

static bool same(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static struct sharedfile *find(const char *path) {
    for (uint32_t i = 0; live > 0 && i < SHAREDFILE_MAX; i++) {
        if (objects[i] != NULL && same(objects[i]->path, path)) {
            return objects[i];
        }
    }
    return NULL;
}

static uint8_t *bytes_of(phys_t frame) {
    return (uint8_t *)mmu_phys_to_virt(frame);
}

/* One at a time loads or writes back an object, and is not ended in the
 * middle (`sched_hold`): a thread killed asleep in the filesystem would
 * leave the object busy for ever. */
static void enter(struct sharedfile *s) {
    s->users++;
    while (s->busy) {
        (void)sched_sleep_until(timer_ns() + 1000000ull);
    }
    s->busy = true;
    sched_hold(1);
}

static void leave(struct sharedfile *s) {
    s->busy = false;
    s->users--;
    sched_hold(-1);
}

/* Fills page i from the file; what lies past the file's end stays zero. */
static int load_page(struct sharedfile *s, uint32_t i) {
    phys_t frame = 0;
    uint32_t got = 0;
    int rc = mem_alloc_zeroed_user_page(&frame);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_read_path_at(s->path, (uint64_t)i * PAGE_BYTES, bytes_of(frame), PAGE_BYTES, &got);
    if (rc != KERR_OK) {
        (void)mem_free_pages(frame, 1);
        return rc;
    }
    s->frame[i] = frame;
    return KERR_OK;
}

static int load_range(struct sharedfile *s, uint64_t offset, uint64_t span) {
    int rc = KERR_OK;
    enter(s);
    for (uint64_t i = offset / PAGE_BYTES; rc == KERR_OK && i < (offset + span) / PAGE_BYTES; i++) {
        rc = s->frame[i] != 0 ? KERR_OK : load_page(s, (uint32_t)i);
    }
    leave(s);
    return rc;
}

/* Every loaded page that begins inside the file, to the file. */
static int write_back(struct sharedfile *s) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    int rc = xfsmount_stat_full(s->path, &mode, &size, &nlink);
    for (uint32_t i = 0; rc == KERR_OK && i < SHAREDFILE_MAX_PAGES; i++) {
        uint64_t at = (uint64_t)i * PAGE_BYTES;
        if (s->frame[i] != 0 && at < size) {
            uint32_t n = size - at < PAGE_BYTES ? (uint32_t)(size - at) : PAGE_BYTES;
            rc = fdobjects_write_path_at(s->path, at, bytes_of(s->frame[i]), n);
        }
    }
    writebacks++;
    return rc;
}

static int flush(struct sharedfile *s) {
    int rc = KERR_OK;
    enter(s);
    if (s->dirty) {
        s->dirty = false; /* before the write: a store during it leaves a mapping that sets it again */
        rc = write_back(s);
    }
    leave(s);
    return rc;
}

static int32_t sharedfile_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    const struct sharedfile *s = f->priv;
    uint64_t i = offset / PAGE_BYTES;
    if (offset % PAGE_BYTES != 0 || i >= SHAREDFILE_MAX_PAGES || s->frame[i] == 0) {
        return KERR_INVAL;
    }
    *phys = s->frame[i];
    return KERR_OK;
}

/* The last mapping went. The object stays findable, marked going, until its
 * pages are in the file: a new mapping of the file waits for that. */
static void sharedfile_release(struct file *f) {
    struct sharedfile *s = f->priv;
    s->going = true; /* nobody new comes in; who is inside finishes first */
    while (s->users > 0) {
        (void)sched_sleep_until(timer_ns() + 1000000ull);
    }
    s->dirty = true; /* mappings stored until now */
    (void)flush(s);
    for (uint32_t i = 0; i < SHAREDFILE_MAX_PAGES; i++) {
        if (s->frame[i] != 0) {
            (void)mem_free_pages(s->frame[i], 1);
        }
    }
    for (uint32_t i = 0; i < SHAREDFILE_MAX; i++) {
        objects[i] = objects[i] == s ? NULL : objects[i];
    }
    live--;
    kfree(s);
}

static const struct file_ops sharedfile_ops = {
    .kind = "shared file",
    .release = sharedfile_release,
    .map_page = sharedfile_map_page,
};

/* A new object in a free slot, with its file. */
static int new_object(const char *path, struct file **out, struct sharedfile **object) {
    uint32_t slot = 0, n = 0;
    struct sharedfile *s;
    while (slot < SHAREDFILE_MAX && objects[slot] != NULL) {
        slot++;
    }
    while (path[n] != '\0') {
        n++;
    }
    if (slot == SHAREDFILE_MAX || n >= PATH_MAX_BYTES) {
        return KERR_NODEV;
    }
    s = kzalloc(sizeof *s);
    *out = s != NULL ? file_new(&sharedfile_ops, s, O_RDWR) : NULL;
    if (*out == NULL) {
        kfree(s);
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; i <= n; i++) {
        s->path[i] = path[i];
    }
    s->holder = *out;
    objects[slot] = s;
    live++;
    *object = s;
    return KERR_OK;
}

/* The object that holds `path` for mappings, as a file with one reference:
 * the live one, or a new one. */
static int object_of(const char *path, struct file **out, struct sharedfile **object) {
    struct sharedfile *s = find(path);
    while (s != NULL && s->going) {
        (void)sched_sleep_until(timer_ns() + 1000000ull); /* its pages are on their way to the file */
        s = find(path);
    }
    if (s != NULL) {
        *out = file_get(s->holder);
        *object = s;
        return KERR_OK;
    }
    return new_object(path, out, object);
}

int sharedfile_attach(const char *path, uint64_t offset, uint64_t span, bool writes,
                      struct file **out) {
    struct sharedfile *s = NULL;
    int rc;
    if (offset % PAGE_BYTES != 0 || span == 0 || span % PAGE_BYTES != 0 ||
        offset + span > (uint64_t)SHAREDFILE_MAX_PAGES * PAGE_BYTES) {
        return KERR_NODEV;
    }
    rc = object_of(path, out, &s);
    if (rc != KERR_OK) {
        return rc;
    }
    s->dirty = s->dirty || writes;
    rc = load_range(s, offset, span);
    if (rc != KERR_OK) {
        file_put(*out);
        *out = NULL;
    }
    return rc;
}

bool sharedfile_live(const char *path) {
    return find(path) != NULL;
}

int sharedfile_flush_path(const char *path) {
    struct sharedfile *s = find(path);
    if (s == NULL || s->going) {
        return KERR_OK;
    }
    s->dirty = true; /* its mappings may have stored since */
    return flush(s);
}

int sharedfile_flush_object(struct file *f) {
    struct sharedfile *s = f->priv;
    if (f->ops != &sharedfile_ops) {
        return KERR_OK;
    }
    s->dirty = true;
    return flush(s);
}

void sharedfile_wrote(const char *path, uint64_t off, uint64_t n) {
    struct sharedfile *s = find(path);
    uint32_t got = 0;
    if (s == NULL || s->going || n == 0) {
        return;
    }
    enter(s);
    for (uint64_t i = off / PAGE_BYTES; i <= (off + n - 1u) / PAGE_BYTES && i < SHAREDFILE_MAX_PAGES; i++) {
        if (s->frame[i] != 0) {
            (void)xfsmount_read_path_at(s->path, i * PAGE_BYTES, bytes_of(s->frame[i]), PAGE_BYTES, &got);
        }
    }
    leave(s);
}

void sharedfile_truncated(const char *path, uint64_t size) {
    const struct sharedfile *s = find(path);
    for (uint64_t i = size / PAGE_BYTES; s != NULL && i < SHAREDFILE_MAX_PAGES; i++) {
        uint32_t keep = i == size / PAGE_BYTES ? (uint32_t)(size % PAGE_BYTES) : 0u;
        for (uint32_t b = keep; s->frame[i] != 0 && b < PAGE_BYTES; b++) {
            bytes_of(s->frame[i])[b] = 0;
        }
    }
}

void sharedfile_moved(const char *from, const char *to) {
    struct sharedfile *s = find(from);
    uint32_t i = 0;
    if (s == NULL) {
        return;
    }
    for (; to[i] != '\0' && i + 1u < PATH_MAX_BYTES; i++) {
        s->path[i] = to[i];
    }
    s->path[i] = '\0';
}

void sharedfile_forget(const char *path) {
    struct sharedfile *s = find(path);
    if (s != NULL) {
        s->path[0] = '\0'; /* no file of this name is its file any more: found by nobody, written nowhere */
    }
}

void sharedfile_report(uint32_t *count, uint64_t *pages, uint64_t *written) {
    *count = 0;
    *pages = 0;
    *written = writebacks;
    for (uint32_t i = 0; i < SHAREDFILE_MAX; i++) {
        for (uint32_t p = 0; objects[i] != NULL && p < SHAREDFILE_MAX_PAGES; p++) {
            *pages += objects[i]->frame[p] != 0 ? 1u : 0u;
        }
        *count += objects[i] != NULL ? 1u : 0u;
    }
}
