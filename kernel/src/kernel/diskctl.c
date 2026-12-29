#include "kernel/diskctl.h"

#include <stddef.h>

#include "core/console.h"
#include "core/diskcmd.h"
#include "core/errno.h"
#include "core/fat/fat.h"
#include "core/parttable.h"
#include "core/xfs/xfs.h"
#include "kernel/disk.h"
#include "kernel/random.h"
#include "kernel/volumes.h"
#include "kernel/wallclock.h"
#include "lib/kfmt.h"

/* How many partitions a disk is looked at for before its table is changed:
 * more than a table here holds, so one that has more is seen to. */
#define SEEN_MAX (PARTITION_MAX * 4u)
#define LAST_MAX 96u

static const char *(*model_of)(const char *kind);
static bool busy;
static char last[LAST_MAX];
static int last_rc;

void diskctl_set_model_of(const char *(*fn)(const char *kind)) {
    model_of = fn;
}

static bool same(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static bool mounted(uint32_t vol) {
    bool ro = false;
    return volumes_mount_point_of(vol, &ro) != NULL;
}

bool diskctl_protected(uint32_t vol) {
    const struct volinfo *v = disk_volume_info(vol);
    bool ro = false;
    const char *at = volumes_mount_point_of(vol, &ro);
    if (v == NULL) {
        return false;
    }
    if (vol == disk_root_volume() || (at != NULL && (same(at, "/") || same(at, VOLUMES_BOOT_DIR)))) {
        return true;
    }
    return v->root_disk && same(v->label, VOLUMES_BOOT_LABEL);
}

/* Whether any volume of disk `d` is one the system stands on. */
static bool holds_the_system(uint32_t d) {
    struct disk_place place;
    for (uint32_t v = 0; v < disk_volume_count(); v++) {
        if (disk_volume_place(v, &place) && place.disk == d && diskctl_protected(v)) {
            return true;
        }
    }
    return false;
}

static const char *table_name(enum partition_table t) {
    return t == PARTITION_TABLE_GPT ? "gpt" : (t == PARTITION_TABLE_DOS ? "dos" : "none");
}

static uint32_t disk_line(char *out, uint32_t room, uint32_t d) {
    struct disk_facts f;
    const char *model;
    if (!disk_facts_of(d, &f)) {
        return 0;
    }
    model = model_of != NULL ? model_of(f.kind) : NULL;
    return (uint32_t)kfmt_snprintf(out, room, "disk %s %s %llu %u %s %s %s\n", f.name, f.kind,
                                   (unsigned long long)(f.dev->blocks * f.dev->block_size),
                                   f.dev->block_size, table_name(f.table),
                                   holds_the_system(d) ? "system" : (f.late ? "removable" : "fixed"),
                                   model != NULL && model[0] != '\0' ? model : "-");
}

/* A volume's flags, comma-separated, or `-`. */
static void flags_of(uint32_t vol, char *out, uint32_t room) {
    bool ro = false;
    const char *at = volumes_mount_point_of(vol, &ro);
    size_t n = kfmt_snprintf(out, room, "%s%s%s%s%s", at != NULL ? "mounted," : "",
                          at != NULL && ro ? "ro," : "", vol == disk_root_volume() ? "root," : "",
                          diskctl_protected(vol) && vol != disk_root_volume() ? "boot," : "",
                          diskctl_protected(vol) ? "protected," : "");
    if (n == 0 || n >= room) {
        (void)kfmt_snprintf(out, room, "-");
    } else {
        out[n - 1u] = '\0'; /* the last comma */
    }
}

static uint32_t part_line(char *out, uint32_t room, uint32_t vol, uint32_t d) {
    const struct volinfo *v = disk_volume_info(vol);
    struct disk_place place;
    struct disk_facts f;
    char flags[48];
    bool ro = false;
    const char *at = volumes_mount_point_of(vol, &ro);
    if (v == NULL || !disk_volume_place(vol, &place) || place.disk != d || !disk_facts_of(d, &f)) {
        return 0;
    }
    flags_of(vol, flags, sizeof flags);
    return (uint32_t)kfmt_snprintf(out, room, "part %s %s %llu %llu %s %s %s %s\n", v->name, f.name,
                                   (unsigned long long)place.first,
                                   (unsigned long long)place.sectors, v->fstype, flags,
                                   at != NULL ? at : "-", v->label[0] != '\0' ? v->label : "-");
}

uint32_t diskctl_disks_text(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t d = 0; d < disk_count() && at < room; d++) {
        at += disk_line(out + at, room - at, d);
        for (uint32_t v = 0; v < disk_volume_count() && at < room; v++) {
            at += part_line(out + at, room - at, v, d);
        }
    }
    return at < room ? at : room; /* a line that did not fit ends the list */
}

uint32_t diskctl_state_text(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "state %s\nlast %s -> %d\n", busy ? "busy" : "idle",
                                   last[0] != '\0' ? last : "-", last_rc);
}

/* Why volume `vol` may not be given a new filesystem, or KERR_OK. */
static int format_refusal(uint32_t vol) {
    if (disk_volume_info(vol) == NULL) {
        return KERR_NOENT;
    }
    if (diskctl_protected(vol)) {
        return KERR_PERM;
    }
    return mounted(vol) ? KERR_BUSY : KERR_OK;
}

static int make_filesystem(const struct diskcmd *c, const struct disk_place *place) {
    if (c->fat) {
        struct fat_mkfs_options opt = {.label = c->label, .hidden = (uint32_t)place->first,
                                       .now_s = wallclock_seconds()};
        random_fill(&opt.serial, sizeof opt.serial);
        return fat_mkfs(place->dev, &opt);
    }
    struct xfs_mkfs_options opt = {.label = c->label, .now_s = wallclock_seconds()};
    random_fill(opt.random, sizeof opt.random);
    return xfs_mkfs(place->dev, &opt);
}

static int format(const struct diskcmd *c) {
    uint32_t vol = disk_volume_named(c->target);
    struct disk_place place;
    struct disk_facts f;
    int rc = format_refusal(vol);
    if (rc != KERR_OK || !disk_volume_place(vol, &place) || !disk_facts_of(place.disk, &f)) {
        return rc != KERR_OK ? rc : KERR_NOENT;
    }
    rc = make_filesystem(c, &place);
    if (rc == KERR_OK && !place.whole) {
        /* The table's type follows what the partition holds; a table of a
         * shape not written here keeps the type it had. */
        int typed = parttable_set_fat(f.dev, place.first, c->fat);
        if (typed != KERR_OK) {
            kprintf("diskctl: %s formatted; its type in the table was left (rc %d)\n", c->target, typed);
        }
    }
    disk_reprobe(vol);
    return rc;
}

/* Why disk `d` may not be given the table `t`, or KERR_OK: every volume
 * the system stands on, and every mounted one, must be in it where it is,
 * and in a table of the kind the disk has. */
static int table_refusal(uint32_t d, const struct parttable *t, enum partition_table now) {
    struct disk_place place;
    for (uint32_t v = 0; v < disk_volume_count(); v++) {
        bool kept;
        if (!disk_volume_place(v, &place) || place.disk != d ||
            !(diskctl_protected(v) || mounted(v))) {
            continue;
        }
        kept = !place.whole && t->kind == now && diskcmd_keeps(t, place.first, place.sectors);
        if (!kept) {
            return diskctl_protected(v) ? KERR_PERM : KERR_BUSY;
        }
    }
    return KERR_OK;
}

/* How many partitions the disk has now, and in which table. */
static int look_at(const struct disk_facts *f, uint32_t *found, enum partition_table *kind) {
    static struct partition seen[SEEN_MAX];
    return partition_scan_table((struct blockdev *)f->dev, seen, SEEN_MAX, found, kind);
}

/* The disk read again after a table was written, whether or not the write
 * reached its end: the list follows what is on the disk. The write's own
 * failure is the one reported. */
static int reread_after(int wrote, uint32_t d) {
    int reread = disk_reread(d, mounted);
    return wrote != KERR_OK ? wrote : reread;
}

static int write_table(const struct diskcmd *c, uint32_t d, const struct disk_facts *f) {
    static uint8_t random[PARTTABLE_RANDOM_BYTES];
    struct parttable t = c->table;
    int rc = KERR_OK;
    if (t.kind == PARTITION_TABLE_NONE) {
        return reread_after(parttable_clear(f->dev), d);
    }
    if (t.count == 0) {
        rc = parttable_whole(t.kind, f->dev, false, &t);
    }
    random_fill(random, sizeof random);
    return rc != KERR_OK ? rc : reread_after(parttable_write(f->dev, &t, random), d);
}

static int table(const struct diskcmd *c) {
    uint32_t d = disk_named(c->target), found = 0;
    enum partition_table now = PARTITION_TABLE_NONE;
    struct disk_facts f;
    int rc;
    if (d == DISK_NONE || !disk_facts_of(d, &f)) {
        return KERR_NOENT;
    }
    rc = look_at(&f, &found, &now);
    if (rc == KERR_OK && found > PARTITION_MAX) {
        rc = KERR_NOTSUP; /* a rewrite would lose the ones not kept here */
    }
    rc = rc != KERR_OK ? rc : table_refusal(d, &c->table, now);
    return rc != KERR_OK ? rc : write_table(c, d, &f);
}

static void remember(const char *text, uint32_t n, int rc) {
    uint32_t i = 0;
    for (; i < n && i + 1u < LAST_MAX && text[i] != '\n' && text[i] != '\0'; i++) {
        last[i] = text[i];
    }
    last[i] = '\0';
    last_rc = rc;
}

int32_t diskctl_written(const char *text, uint32_t n) {
    static struct diskcmd cmd;
    int rc;
    if (busy) {
        return KERR_BUSY; /* the makers keep one set of buffers */
    }
    rc = diskcmd_parse(text, n, &cmd);
    if (rc == KERR_OK) {
        busy = true;
        rc = cmd.verb == DISKCMD_FORMAT ? format(&cmd) : table(&cmd);
        busy = false;
    }
    remember(text, n, rc);
    kprintf("diskctl: %s -> %d\n", last, rc);
    return rc < 0 ? rc : (int32_t)n;
}
