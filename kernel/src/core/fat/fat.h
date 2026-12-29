/* fat.h — the FAT filesystem: FAT12, FAT16 and FAT32, with long names.
 *
 * **Why it is here at all.** The board's U-Boot reads FAT and not XFS, so
 * the kernel it boots lives on a FAT partition (docs/BOOTING.md), and a
 * kernel that cannot see that partition cannot replace itself. This is
 * that partition, mounted at `/boot`: read and written, so a new image
 * copied there from a running system is what the next boot loads.
 *
 * Pure over the buffer cache, like the XFS core, and judged the same way:
 * by the vendor's checker (`fsck.fat -n`) on images `mkfs.vfat` made
 * (test/fat_write_test.sh), with mtools reading back what was written.
 *
 * A node is a file or directory found by name; it carries where its own
 * directory entry is, so a write that grows a file can record the new size
 * there. Names are UTF-8 in and out; on disk they are the short 8.3 name
 * every FAT has and, where the name needs one, the long name beside it. */
#ifndef MINIKERN_CORE_FAT_FAT_H
#define MINIKERN_CORE_FAT_FAT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bcache.h"
#include "core/blockdev.h"

#define FAT_NAME_MAX 255u   /* a long name, in UTF-16 units */
#define FAT_LABEL_BYTES 12u /* eleven characters and a NUL */

struct fat {
    struct bcache *cache;
    uint8_t type; /* 12, 16 or 32 */
    uint32_t sector;          /* bytes per sector */
    uint32_t cluster;         /* bytes per cluster */
    uint32_t clusters;        /* data clusters: numbered 2 to clusters + 1 */
    uint32_t fats;            /* copies of the table, all kept identical */
    uint64_t fat_start;       /* byte offset of the first table */
    uint64_t fat_bytes;       /* bytes per table */
    uint64_t root_start;      /* FAT12/16: byte offset of the fixed root directory */
    uint32_t root_entries;    /* FAT12/16: how many entries it holds */
    uint32_t root_cluster;    /* FAT32: the root directory's first cluster */
    uint64_t data_start;      /* byte offset of cluster 2 */
    uint64_t fsinfo;          /* FAT32: byte offset of the FSInfo sector, 0 if none */
    uint32_t free_clusters;   /* counted at mount, kept as clusters move */
    uint32_t next_free;       /* where the next search for a free cluster starts */
    char label[FAT_LABEL_BYTES];
    uint64_t now_s;           /* the wall clock for timestamps, set by whoever mounts it */
    bool writable;
    bool mounted;
    bool flush_later; /* fatmount: a write to a file is not flushed at once (a stick; never /boot) */
    bool owes_a_flush; /* such a write happened since the last flush */
    struct {
        uint32_t first, n, cluster; /* the chain from `first` has `cluster` as its `n`th; first 0: nothing */
    } walk;                         /* where fat_nth_cluster last got to */
};

/* A file or directory, and where its directory entry is. The root
 * directory has no entry (`entry` is 0). */
struct fat_node {
    uint32_t first;    /* first cluster, 0 for an empty file or the FAT12/16 root */
    uint32_t size;     /* bytes; 0 for a directory */
    uint8_t attr;
    bool dir;
    uint64_t entry;    /* byte offset of its short entry on the volume */
    uint16_t mtime;    /* DOS time and date, as stored */
    uint16_t mdate;
};

struct fat_dirent {
    char name[FAT_NAME_MAX * 3u + 1u]; /* UTF-8, NUL-terminated */
    struct fat_node node;
};

typedef int (*fat_dirent_fn)(void *self, const struct fat_dirent *e);

/* A node's stored DOS time and date (`mtime`, `mdate`) as Unix seconds,
 * read as UTC (FAT keeps no zone; this kernel writes UTC). 0 for a date
 * never set. Two-second resolution, as stored. */
uint64_t fat_unix_time(uint16_t time, uint16_t date);

/* Whether a volume's first sector is a FAT boot sector, and its label — the
 * volume label in the boot sector, as `mkfs.vfat -n` writes it, trailing
 * spaces dropped. Reads nothing beyond the sector it is given. */
bool fat_superblock_label(const uint8_t *sector, uint32_t len, char out[FAT_LABEL_BYTES]);

/* Mounts the FAT on `cache`, counting its free clusters. Writable when the
 * device is. KERR_INVAL for a boot sector whose geometry does not add up. */
int fat_mount(struct fat *fs, struct bcache *cache);

int fat_root(const struct fat *fs, struct fat_node *out);
int fat_lookup(struct fat *fs, const struct fat_node *dir, const char *name, uint32_t len,
               struct fat_node *out);
int fat_path_lookup(struct fat *fs, const char *path, struct fat_node *out);
int fat_list(struct fat *fs, const struct fat_node *dir, fat_dirent_fn fn, void *self);

int fat_read(struct fat *fs, const struct fat_node *node, uint64_t off, void *buf, uint32_t len,
             uint32_t *got);

/* Writes at `off`, growing the file — and its clusters — as needed, and
 * records the new size in its entry; `node` is updated to match. */
int fat_write(struct fat *fs, struct fat_node *node, uint64_t off, const void *buf, uint32_t len,
              uint32_t *put);

/* Makes the file `size` bytes long: shorter frees the clusters past the
 * end, longer fills with zeroes, as FAT has no holes. */
int fat_truncate(struct fat *fs, struct fat_node *node, uint32_t size, uint64_t now_s);

/* Makes a file (or, with `dir`, a directory with its `.` and `..`) called
 * `name` in `dir`. KERR_EXIST when the name is taken. */
int fat_create(struct fat *fs, const struct fat_node *dir, const char *name, uint32_t len,
               bool is_dir, uint64_t now_s, struct fat_node *out);

/* Removes `name` from `dir`, freeing its clusters. A directory must be
 * empty (KERR_NOTEMPTY). */
int fat_unlink(struct fat *fs, const struct fat_node *dir, const char *name, uint32_t len);

/* Moves a name, replacing a file at the destination. */
int fat_rename(struct fat *fs, const struct fat_node *from_dir, const char *from,
               uint32_t from_len, const struct fat_node *to_dir, const char *to,
               uint32_t to_len, uint64_t now_s);

/* Writes the free count back to FSInfo and makes everything durable. */
int fat_flush(struct fat *fs);

/* What a new FAT volume is given. */
struct fat_mkfs_options {
    const char *label;   /* up to 11 characters, upper-cased; NULL or "" for none */
    uint32_t serial;     /* the volume's identity ("166C-AF3E"): random */
    uint32_t hidden;     /* sectors before the partition, as the boot sector records */
    uint64_t now_s;      /* stamps the label's entry */
};

/* The smallest device `fat_mkfs` takes: below it FAT12 would be the format,
 * which nothing is made in any more. */
#define FAT_MKFS_MIN_BYTES (4u * 1048576u)

/* **Makes an empty FAT volume on `dev`**, everything there before lost.
 *
 * FAT32 from 256 MiB up and FAT16 below, the cluster growing with the
 * volume as Microsoft's tables have it, so a camera or a television reads
 * it. Two tables, the label in the boot sector and in the root directory,
 * FAT32's FSInfo and backup boot sector where `mkfs.vfat` puts them.
 * KERR_INVAL for a device too small or one whose blocks are not sectors
 * FAT can name (512 to 4096 bytes). Judged by `fsck.fat` (fat_mkfs_test). */
int fat_mkfs(const struct blockdev *dev, const struct fat_mkfs_options *opt);

/* ── checking and repair (fat_check.c; plan K10.10) ────────────────────────
 *
 * What a scan of a FAT volume looks at, as ScanDisk did: that the copies of
 * the table agree; that every file's and folder's chain runs through
 * clusters that are its own and ends; that a file's size and its chain
 * agree; and that no allocated cluster is left that nothing owns. With
 * `fix` each is put right the plain way: the copies made the first's, a
 * chain cut where it goes wrong, a size made its chain's (or a chain cut to
 * its size), lost clusters freed, the free count set. */
struct fat_check_opts {
    bool fix;            /* repair what is found; else write nothing */
    uint8_t *arena;      /* a bit a cluster and the folders still to visit: fat_check_arena bytes */
    uint64_t arena_bytes;
    /* Told how far it is, in thousandths, and what it is doing. May be NULL. */
    void (*progress)(void *self, uint32_t permille, const char *what);
    void *self;
};

struct fat_check_report {
    uint32_t folders, files;  /* looked at */
    uint32_t table_differs;   /* entries on which the copies of the table disagree */
    uint32_t chains_cut;      /* chains that ran into a free, bad or impossible cluster */
    uint32_t crossed;         /* chains that ran into a cluster another file has */
    uint32_t sizes_wrong;     /* a size larger than its chain holds, or a chain longer than its size needs */
    uint32_t lost_chains;     /* chains of allocated clusters that nothing owns */
    uint32_t lost_clusters;   /* and the clusters in them */
    uint32_t free_wrong;      /* 1 when the free count that is kept was not the table's */
};

/* How much arena a check of `fs` needs. */
uint64_t fat_check_arena(const struct fat *fs);

/* Everything found, counted once each. */
uint32_t fat_check_found(const struct fat_check_report *r);

/* Checks `fs`, which must be mounted (and writable to fix). KERR_OK:
 * nothing was wrong, or everything found was repaired. KERR_UCLEAN: not
 * fixing, and something was found. KERR_NOMEM: the arena is too small (too
 * many folders wait to be visited). KERR_ROFS: asked to fix a volume that
 * is not writable. Any other: the device's. */
int fat_check(struct fat *fs, const struct fat_check_opts *o, struct fat_check_report *r);

#endif
