/* fat_check — a FAT volume scanned and put right (plan K10.10; see fat.h). */
#include <stddef.h>

#include "core/errno.h"
#include "core/fat/fat_internal.h"

#define VISIT_BYTES 4096u /* room for the folders waiting to be visited: 1024 at once */

/* A check under way. */
struct check {
    struct fat *fs;
    const struct fat_check_opts *o;
    struct fat_check_report *r;
    uint8_t *owned;    /* a bit a cluster: some file or folder has it */
    uint32_t *waiting; /* first clusters of folders still to visit */
    uint32_t waiting_n, waiting_room;
    uint32_t seen;     /* clusters given an owner so far: the progress of the walk */
    int rc;            /* the first failure of a callback */
};

uint64_t fat_check_arena(const struct fat *fs) {
    return (uint64_t)(fs->clusters + 2u) / 8u + 1u + VISIT_BYTES;
}

uint32_t fat_check_found(const struct fat_check_report *r) {
    return r->table_differs + r->chains_cut + r->crossed + r->sizes_wrong + r->lost_chains + r->free_wrong;
}

static bool owned(const struct check *k, uint32_t c) {
    return (k->owned[c / 8u] >> (c % 8u) & 1u) != 0;
}

static void own(struct check *k, uint32_t c, bool yes) {
    k->owned[c / 8u] = (uint8_t)(yes ? k->owned[c / 8u] | (1u << (c % 8u)) : k->owned[c / 8u] & ~(1u << (c % 8u)));
}

static void tell(const struct check *k, uint32_t permille, const char *what) {
    if (k->o->progress != NULL) {
        k->o->progress(k->o->self, permille > 1000u ? 1000u : permille, what);
    }
}

/* ── the copies of the table ───────────────────────────────────────────── */

/* Every entry of every other copy against the first; with `fix`, made the first's. */
static int compare_the_copies(struct check *k) {
    struct fat *fs = k->fs;
    int rc = KERR_OK;
    for (uint32_t c = 2; rc == KERR_OK && fs->fats > 1u && c < fs->clusters + 2u; c++) {
        uint32_t first = 0, other = 0;
        bool differs = false;
        rc = fat_get(fs, c, &first);
        for (uint32_t copy = 1; rc == KERR_OK && copy < fs->fats; copy++) {
            rc = fat_get_copy(fs, copy, c, &other);
            differs = differs || other != first;
        }
        if (rc == KERR_OK && differs) {
            k->r->table_differs++;
            rc = k->o->fix ? fat_set(fs, c, first) : KERR_OK;
        }
        if ((c & 0x3fffu) == 0) {
            tell(k, (uint32_t)((uint64_t)c * 200u / (fs->clusters + 2u)), "Comparing the copies of the table");
        }
    }
    return rc;
}

/* ── the chains ────────────────────────────────────────────────────────── */

/* The node's entry written with its first cluster and size as they are now. */
static int store(struct check *k, const struct fat_node *n) {
    uint8_t e[FAT_ENTRY];
    int rc = n->entry == 0 ? KERR_OK : fat_pread(k->fs, n->entry, e, sizeof e); /* the root has none */
    if (rc != KERR_OK || n->entry == 0) {
        return rc;
    }
    fat_put16(e + FAT_DE_HICLUST, k->fs->type == 32 ? (uint16_t)(n->first >> 16) : 0);
    fat_put16(e + FAT_DE_LOCLUST, (uint16_t)n->first);
    fat_put32(e + FAT_DE_SIZE, n->dir ? 0 : n->size);
    return fat_pwrite(k->fs, n->entry, e, sizeof e);
}

/* The chain ended after `last` (0: the node has no cluster left). */
static int cut_after(struct check *k, struct fat_node *n, uint32_t last) {
    if (!k->o->fix) {
        return KERR_OK;
    }
    if (last == 0) {
        n->first = 0;
        return KERR_OK;
    }
    return fat_set(k->fs, last, fat_end_mark(k->fs));
}

/* Walks the node's chain, giving each cluster to it: `*count` clusters that
 * are soundly its own, the chain cut where it meets a cluster that cannot
 * be (out of range, free in the table, or another's). `*changed` when the
 * node's entry is to be written. */
static int walk_the_chain(struct check *k, struct fat_node *n, uint32_t *count, bool *changed) {
    uint32_t c = n->first, last = 0, next = 0;
    int rc = KERR_OK;
    *count = 0;
    while (rc == KERR_OK && c != 0) {
        bool mine = fat_cluster_ok(k->fs, c) && !owned(k, c);
        rc = mine ? fat_get(k->fs, c, &next) : KERR_OK;
        if (rc != KERR_OK) {
            break;
        }
        if (!mine || next == FAT_CLUSTER_FREE) {
            k->r->crossed += fat_cluster_ok(k->fs, c) && owned(k, c) ? 1u : 0u;
            k->r->chains_cut += fat_cluster_ok(k->fs, c) && owned(k, c) ? 0u : 1u;
            *changed = *changed || last == 0;
            return cut_after(k, n, last);
        }
        own(k, c, true);
        k->seen++;
        (*count)++;
        last = c;
        c = fat_is_end(k->fs, next) ? 0 : next;
    }
    return rc;
}

/* The clusters of the node's chain past its first `keep`, freed. */
static int free_past(struct check *k, struct fat_node *n, uint32_t keep) {
    uint32_t c = n->first, next = 0, last = 0;
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && c != 0; i++) {
        rc = fat_get(k->fs, c, &next);
        if (rc == KERR_OK && i >= keep) {
            own(k, c, false);
            rc = fat_set(k->fs, c, FAT_CLUSTER_FREE);
            k->fs->free_clusters++;
        }
        last = i < keep ? c : last;
        c = rc == KERR_OK && !fat_is_end(k->fs, next) && fat_cluster_ok(k->fs, next) ? next : 0;
    }
    k->fs->walk.first = 0; /* the remembered place may be in what was freed */
    n->first = keep == 0 ? 0 : n->first;
    return rc != KERR_OK || keep == 0 ? rc : fat_set(k->fs, last, fat_end_mark(k->fs));
}

/* A file's size against its chain of `count` clusters: a size its chain
 * cannot hold is made what it holds; a chain longer than the size needs is
 * cut to it. */
static int agree_on_the_size(struct check *k, struct fat_node *n, uint32_t count, bool *changed) {
    uint32_t need = (uint32_t)(((uint64_t)n->size + k->fs->cluster - 1u) / k->fs->cluster);
    if (need == count) {
        return KERR_OK;
    }
    k->r->sizes_wrong++;
    if (!k->o->fix) {
        return KERR_OK;
    }
    *changed = true;
    if (need > count) {
        n->size = count * k->fs->cluster;
        return KERR_OK;
    }
    return free_past(k, n, need);
}

/* One file or folder: its chain walked, its size settled, its entry written
 * when either changed it. A folder waits to be visited in its turn. */
static int check_node(struct check *k, struct fat_node *n) {
    uint32_t count = 0;
    bool changed = false;
    int rc = walk_the_chain(k, n, &count, &changed);
    rc = rc != KERR_OK || n->dir ? rc : agree_on_the_size(k, n, count, &changed);
    rc = rc != KERR_OK || !changed || !k->o->fix ? rc : store(k, n);
    if (rc == KERR_OK && n->dir && n->first != 0) {
        if (k->waiting_n == k->waiting_room) {
            return KERR_NOMEM;
        }
        k->waiting[k->waiting_n++] = n->first;
    }
    return rc;
}

static bool dots(const char *name) {
    return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

static int one_entry(void *self, const struct fat_dirent *e) {
    struct check *k = self;
    struct fat_node n = e->node;
    if (dots(e->name) || k->rc != KERR_OK) {
        return KERR_OK;
    }
    k->r->folders += n.dir ? 1u : 0u;
    k->r->files += n.dir ? 0u : 1u;
    k->rc = check_node(k, &n);
    return KERR_OK;
}

/* Every folder from the root down, each one's entries checked; a folder
 * found is visited after the one it was found in. */
static int walk_the_tree(struct check *k) {
    struct fat_node root;
    uint32_t used = k->fs->clusters - k->fs->free_clusters;
    int rc = fat_root(k->fs, &root);
    rc = rc != KERR_OK ? rc : check_node(k, &root); /* FAT32's root is a chain like any folder's */
    rc = rc != KERR_OK ? rc : fat_list(k->fs, &root, one_entry, k);
    while (rc == KERR_OK && k->rc == KERR_OK && k->waiting_n > 0) {
        struct fat_node dir = {.first = k->waiting[--k->waiting_n], .dir = true};
        if (dir.first == root.first) {
            continue; /* the root, already listed */
        }
        rc = fat_list(k->fs, &dir, one_entry, k);
        tell(k, 200u + (uint32_t)((uint64_t)k->seen * 500u / (used != 0 ? used : 1u)), "Checking files and folders");
    }
    return rc != KERR_OK ? rc : k->rc;
}

/* ── what nothing owns ─────────────────────────────────────────────────── */

/* Allocated clusters no chain reached: counted (a chain for each that ends
 * one), and with `fix` freed. */
static int free_the_lost(struct check *k) {
    struct fat *fs = k->fs;
    uint32_t bad = fat_end_mark(fs) & ~8u; /* ...F7: a cluster marked bad, which is nobody's on purpose */
    int rc = KERR_OK;
    for (uint32_t c = 2; rc == KERR_OK && c < fs->clusters + 2u; c++) {
        uint32_t v = 0;
        rc = fat_get(fs, c, &v);
        if (rc == KERR_OK && v != FAT_CLUSTER_FREE && v != bad && !owned(k, c)) {
            k->r->lost_clusters++;
            k->r->lost_chains += fat_is_end(fs, v) || !fat_cluster_ok(fs, v) ? 1u : 0u;
            rc = k->o->fix ? fat_set(fs, c, FAT_CLUSTER_FREE) : KERR_OK;
            fs->free_clusters += k->o->fix ? 1u : 0u; /* the count kept follows what this frees */
        }
        if ((c & 0x3fffu) == 0) {
            tell(k, 700u + (uint32_t)((uint64_t)c * 280u / (fs->clusters + 2u)), "Looking for lost clusters");
        }
    }
    k->r->lost_chains += k->r->lost_clusters != 0 && k->r->lost_chains == 0 ? 1u : 0u; /* a ring has no end */
    return rc;
}

/* The free count that is kept against the table's; with `fix`, set and written. */
static int settle_the_free_count(struct check *k) {
    uint32_t free_now = 0;
    int rc = fat_count_free(k->fs, &free_now);
    if (rc != KERR_OK) {
        return rc;
    }
    k->r->free_wrong = free_now != k->fs->free_clusters ? 1u : 0u;
    if (k->o->fix) {
        k->fs->free_clusters = free_now;
        rc = fat_flush(k->fs);
    }
    return rc;
}

int fat_check(struct fat *fs, const struct fat_check_opts *o, struct fat_check_report *r) {
    uint64_t bitmap = (uint64_t)(fs->clusters + 2u) / 8u + 1u;
    struct check k = {.fs = fs, .o = o, .r = r, .owned = o->arena, .rc = KERR_OK};
    int rc;
    *r = (struct fat_check_report){0};
    if (!fs->mounted || o->arena == NULL || o->arena_bytes < bitmap + 64u) {
        return fs->mounted ? KERR_NOMEM : KERR_INVAL;
    }
    if (o->fix && !fs->writable) {
        return KERR_ROFS;
    }
    for (uint64_t i = 0; i < o->arena_bytes; i++) {
        o->arena[i] = 0;
    }
    k.waiting = (uint32_t *)(void *)(o->arena + ((bitmap + 7u) & ~7ull));
    k.waiting_room = (uint32_t)((o->arena_bytes - ((bitmap + 7u) & ~7ull)) / sizeof(uint32_t));
    tell(&k, 0, "Comparing the copies of the table");
    rc = compare_the_copies(&k);
    rc = rc != KERR_OK ? rc : walk_the_tree(&k);
    rc = rc != KERR_OK ? rc : free_the_lost(&k);
    rc = rc != KERR_OK ? rc : settle_the_free_count(&k);
    tell(&k, 1000u, "Done");
    return rc != KERR_OK ? rc : (!o->fix && fat_check_found(r) != 0 ? KERR_UCLEAN : KERR_OK);
}
