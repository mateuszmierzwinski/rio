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

static const char *(*model_of)(const char *kind, const char *name);
static bool busy;
static char last[LAST_MAX];
static int last_rc;
static uint32_t progress_permille;       /* how far the check or repair that runs is */
static char progress_what[48];           /* and what it is doing */
static char report[200];                 /* what the last one found */
static char safe_disk[DISKCMD_NAME_MAX]; /* the disk that was ejected: it may be pulled out */
static uint32_t pulled_in_use;           /* how many disks went with a volume still mounted */
static char pulled_model[48];            /* the last of them */

static int (*sync_all)(void);

void diskctl_set_sync(int (*sync)(void)) {
    sync_all = sync;
}

void diskctl_set_model_of(const char *(*fn)(const char *kind, const char *name)) {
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

/* Whether volume `vol` is one the system stands on: the root's, or the
 * boot's (mounted at /boot, or labelled BOOT on the root's disk). */
static bool diskctl_protected(uint32_t vol) {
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

/* Whether a volume of disk `d` is mounted. */
static bool in_use(uint32_t d) {
    struct disk_place place;
    for (uint32_t v = 0; v < disk_volume_count(); v++) {
        if (disk_volume_place(v, &place) && place.disk == d && mounted(v)) {
            return true;
        }
    }
    return false;
}

/* What a disk is to a tool: the system's, fixed, one that may come and go,
 * or one that was ejected and has nothing mounted since. */
static const char *state_of(uint32_t d, const struct disk_facts *f) {
    if (holds_the_system(d)) {
        return "system";
    }
    if (!f->late) {
        return "fixed";
    }
    return same(f->name, safe_disk) && !in_use(d) ? "ejected" : "removable";
}

static uint32_t disk_line(char *out, uint32_t room, uint32_t d) {
    struct disk_facts f;
    const char *model;
    if (!disk_facts_of(d, &f)) {
        return 0;
    }
    model = model_of != NULL ? model_of(f.kind, f.name) : NULL;
    return (uint32_t)kfmt_snprintf(out, room, "disk %s %s %llu %u %s %s %s\n", f.name, f.kind,
                                   (unsigned long long)(f.dev->blocks * f.dev->block_size),
                                   f.dev->block_size, table_name(f.table),
                                   state_of(d, &f),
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
    return (uint32_t)kfmt_snprintf(out, room, "state %s\nlast %s -> %d\npulled-in-use %u %s\nprogress %u %s\nreport %s\n",
                                   busy ? "busy" : "idle", last[0] != '\0' ? last : "-", last_rc,
                                   pulled_in_use, pulled_model[0] != '\0' ? pulled_model : "-", progress_permille,
                                   progress_what[0] != '\0' ? progress_what : "-", report[0] != '\0' ? report : "-");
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

static void copy_text(char *out, uint32_t room, const char *in) {
    uint32_t i = 0;
    for (; in != NULL && in[i] != '\0' && i + 1u < room; i++) {
        out[i] = in[i];
    }
    out[i] = '\0';
}

/* Volume `v` unmounted, when it is mounted: KERR_BUSY while a program has a file open on it. */
static int unmount_one(uint32_t v) {
    char at[64];
    bool ro = false;
    const char *where = volumes_mount_point_of(v, &ro);
    if (where == NULL) {
        return KERR_OK;
    }
    copy_text(at, sizeof at, where); /* the slot's own text goes with the slot */
    return volumes_umount(at);
}

/* **Safely remove**: what programs wrote is written, each volume of the disk
 * unmounted, the device told to keep what it has. After it the disk reads
 * `ejected` until something of it is mounted again, and pulling it out is
 * no loss. KERR_PERM for the system's disk, KERR_BUSY with a file open. */
static int eject(const struct diskcmd *c) {
    uint32_t d = disk_named(c->target);
    struct disk_place place;
    struct disk_facts f;
    int rc;
    if (d == DISK_NONE || !disk_facts_of(d, &f)) {
        return KERR_NOENT;
    }
    if (holds_the_system(d)) {
        return KERR_PERM;
    }
    rc = sync_all != NULL ? sync_all() : KERR_OK; /* what programs wrote, to their filesystems */
    for (uint32_t v = 0; rc == KERR_OK && v < disk_volume_count(); v++) {
        rc = disk_volume_place(v, &place) && place.disk == d ? unmount_one(v) : KERR_OK;
    }
    rc = rc != KERR_OK || f.dev->flush == NULL ? rc : f.dev->flush(f.dev->self);
    if (rc == KERR_OK) {
        copy_text(safe_disk, sizeof safe_disk, f.name);
    }
    return rc;
}

void diskctl_disk_went(const char *name, bool was_in_use, const char *model) {
    if (same(name, safe_disk)) {
        safe_disk[0] = '\0';
    }
    if (was_in_use) {
        pulled_in_use++;
        copy_text(pulled_model, sizeof pulled_model, model);
    }
}

/* Where volume `v` is mounted by itself: under /volumes by its label made
 * fit for a path (letters, digits, '-' and '_'), or by its name without one. */
static void automount_point(const struct volinfo *v, bool by_label, char *out, uint32_t room) {
    char clean[VOLINFO_LABEL_MAX];
    uint32_t n = 0;
    for (uint32_t i = 0; by_label && v->label[i] != '\0' && n + 1u < sizeof clean; i++) {
        char c = v->label[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_') {
            clean[n++] = c;
        }
    }
    clean[n] = '\0';
    (void)kfmt_snprintf(out, room, "/volumes/%s", n != 0 ? clean : v->name);
}

/* A volume mounted under /volumes by its label, or by its name when another
 * has the label already. */
static int mount_by_label(const struct volinfo *info) {
    char at[64];
    int rc;
    automount_point(info, true, at, sizeof at);
    rc = volumes_mount_named(info->name, at, info->fstype, false);
    if (rc == KERR_BUSY) {
        automount_point(info, false, at, sizeof at); /* two volumes of one label: the second by its name */
        rc = volumes_mount_named(info->name, at, info->fstype, false);
    }
    return rc;
}

/* **"mount <volume>": a disk is mounted when a person opens it, not when it
 * is plugged in** (Matt, 2026-12-29: "It should be mounted but on first
 * open. We don't want this to be security concern... Mounting only on
 * intentional opening in files or desktop"). Until then the disk is listed
 * and nothing of it is in the filesystem. A volume mounted already is no
 * error; one with no filesystem known here cannot be. */
static int mount_it(const struct diskcmd *c) {
    uint32_t v = disk_volume_named(c->target);
    const struct volinfo *info = disk_volume_info(v);
    bool ro = false;
    if (info == NULL || same(info->fstype, "unknown")) {
        return info == NULL ? KERR_NOENT : KERR_INVAL;
    }
    return volumes_mount_point_of(v, &ro) != NULL ? KERR_OK : mount_by_label(info);
}

/* ── scan and repair (plan K10.10) ─────────────────────────────────────── */

static int (*xfs_check)(const char *path, struct xfs_repair_report *r);
static int (*xfs_repair_at)(const char *path, struct xfs_repair_report *r);

void diskctl_set_xfs(int (*check)(const char *path, struct xfs_repair_report *r),
                     int (*repair)(const char *path, struct xfs_repair_report *r)) {
    xfs_check = check;
    xfs_repair_at = repair;
}

/* What the check that runs says of itself: read by a tool through /proc/diskctl. */
static void note_progress(void *self, uint32_t permille, const char *what) {
    (void)self;
    progress_permille = permille;
    copy_text(progress_what, sizeof progress_what, what);
}

/* The XFS volume mounted at `at`, checked or repaired, and what was found said. */
static int examine_xfs(const char *at, bool fix) {
    struct xfs_repair_report r = {0};
    int rc = KERR_NOSYS;
    xfs_repair_watch(note_progress, NULL);
    if (fix ? xfs_repair_at != NULL : xfs_check != NULL) {
        rc = fix ? xfs_repair_at(at, &r) : xfs_check(at, &r);
    }
    xfs_repair_watch(NULL, NULL);
    (void)kfmt_snprintf(report, sizeof report, "xfs found %llu: %llu inodes checked, %u bad, %u entries removed, %u orphans, %u link counts%s%s",
                        (unsigned long long)xfs_repair_fixes(&r), (unsigned long long)r.inodes_checked, r.inodes_bad,
                        r.entries_removed, r.orphans_linked, r.nlinks_fixed, r.refused != NULL ? "; refused: " : "",
                        r.refused != NULL ? r.refused : "");
    return rc;
}

static int examine_fat(uint32_t vol, bool fix) {
    struct fat_check_report r = {0};
    int rc = volumes_check_fat(vol, fix, &r, note_progress, NULL);
    (void)kfmt_snprintf(report, sizeof report,
                        "vfat found %u: %u files, %u folders, %u table entries differ, %u chains cut, %u crossed, %u sizes, %u lost clusters in %u chains, free count %s",
                        fat_check_found(&r), r.files, r.folders, r.table_differs, r.chains_cut, r.crossed, r.sizes_wrong,
                        r.lost_clusters, r.lost_chains, r.free_wrong != 0 ? "wrong" : "right");
    return rc;
}

/* **Scan, or scan and repair, a volume's filesystem.** A mounted one is
 * examined where it is (XFS with its readers going on, FAT with nobody in
 * it meanwhile); one that is not is mounted for the time under its name.
 * What the system stands on is only scanned (KERR_PERM for a repair). The
 * answer is the check's: KERR_OK nothing found or all repaired, KERR_DIRTY
 * something found and not repaired; `report` says what either way. */
static int examine(const struct diskcmd *c) {
    uint32_t vol = disk_volume_named(c->target);
    const struct volinfo *info = disk_volume_info(vol);
    bool fix = c->verb == DISKCMD_REPAIR, ro = false, brought = false;
    char at[64];
    int rc;
    report[0] = '\0';
    note_progress(NULL, 0, "Starting");
    if (info == NULL) {
        return KERR_NOENT;
    }
    if (fix && diskctl_protected(vol)) {
        return KERR_PERM;
    }
    if (volumes_mount_point_of(vol, &ro) == NULL) {
        automount_point(info, false, at, sizeof at);
        rc = volumes_mount_named(info->name, at, info->fstype, false);
        if (rc != KERR_OK) {
            return same(info->fstype, "unknown") ? KERR_NOTSUP : rc;
        }
        brought = true;
    }
    copy_text(at, sizeof at, volumes_mount_point_of(vol, &ro));
    rc = same(info->fstype, "vfat") ? examine_fat(vol, fix) : examine_xfs(at, fix);
    if (brought) {
        (void)volumes_umount(at);
    }
    return rc;
}

static void remember(const char *text, uint32_t n, int rc) {
    uint32_t i = 0;
    for (; i < n && i + 1u < LAST_MAX && text[i] != '\n' && text[i] != '\0'; i++) {
        last[i] = text[i];
    }
    last[i] = '\0';
    last_rc = rc;
}

static int run(const struct diskcmd *c) {
    switch (c->verb) {
    case DISKCMD_FORMAT:
        return format(c);
    case DISKCMD_EJECT:
        return eject(c);
    case DISKCMD_MOUNT:
        return mount_it(c);
    case DISKCMD_CHECK:
    case DISKCMD_REPAIR:
        return examine(c);
    default:
        return table(c);
    }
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
        rc = run(&cmd);
        busy = false;
    }
    remember(text, n, rc);
    kprintf("diskctl: %s -> %d\n", last, rc);
    return rc < 0 ? rc : (int32_t)n;
}
