/* fat_mkfs — an empty FAT volume laid on a device (fat.h says what kind).
 *
 * Nothing is read and no cache is used: the volume is a few sectors of
 * header and two tables of zeroes, written straight down. */
#include "core/fat/fat.h"

#include <stddef.h>

#include "core/blockfill.h"
#include "core/errno.h"
#include "core/fat/fat_internal.h"

#define MIB 1048576ull
#define FAT32_FROM_BYTES (512u * MIB)
#define FAT16_CLUSTERS_MAX 65000u /* under the 65524 the format allows, with room */
#define FAT16_CLUSTERS_MIN 4085u
#define FAT16_ROOT_ENTRIES 512u
#define FAT32_RESERVED 32u
#define FAT32_BACKUP_BOOT 6u
#define FAT_COPIES 2u
#define FAT_MEDIA_FIXED 0xf8u
#define FAT_ATTR_LABEL 0x08u

/* Where everything lies, in sectors of `bps` bytes. */
struct layout {
    uint32_t bps, spc, reserved, fat_sectors, root_sectors, clusters;
    uint64_t total;
    bool fat32;
};

static uint8_t sec[4096];

static void fill(uint8_t *p, uint8_t v, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        p[i] = v;
    }
}

/* FAT32's cluster by the volume's size, as Microsoft's formatter chooses:
 * 4 KiB to 8 GiB, then doubling to 32 KiB past 32 GiB. */
static uint32_t fat32_cluster_bytes(uint64_t bytes) {
    uint32_t cluster = 4096u;
    for (uint64_t top = 8192u * MIB; bytes > top && cluster < 32768u; top *= 2u) {
        cluster *= 2u;
    }
    return cluster;
}

/* FAT16's: the smallest that keeps the cluster count inside 16 bits. */
static uint32_t fat16_cluster_bytes(uint64_t bytes, uint32_t bps) {
    uint32_t cluster = bps;
    while (bytes / cluster > FAT16_CLUSTERS_MAX && cluster < 32768u) {
        cluster *= 2u;
    }
    return cluster;
}

/* The tables' size from the space they share with the clusters they
 * describe: F sectors each of `per` entries must cover (D - 2F)/spc
 * clusters and the two entries no cluster has. */
static void size_the_tables(struct layout *l) {
    uint64_t shared = l->total - l->reserved - l->root_sectors;
    uint64_t per = l->bps / (l->fat32 ? 4u : 2u);
    uint64_t f = (shared + 2ull * l->spc + per * l->spc + FAT_COPIES - 1u) /
                 (per * l->spc + FAT_COPIES);
    l->fat_sectors = (uint32_t)f;
    l->clusters = (uint32_t)((shared - FAT_COPIES * f) / l->spc);
}

/* **The clusters start on a cluster's boundary** (and on a 4 KiB one, when a
 * cluster is smaller): reserved sectors are added until they do, as mkfs.fat
 * does. A volume here is cached in 4 KiB blocks, and a data area that began
 * between two of them made every page of a file two partial blocks, each
 * read before it was written (64 MiB took 104 MiB of writes on a stick).
 * The tables keep the size they were given (a sector more than the fewer
 * clusters need is allowed), so one step settles it: sizing them again
 * moved the start again, and a 14 GiB volume came out unaligned. */
static void align_the_clusters(struct layout *l) {
    uint32_t align = l->spc * l->bps >= 4096u ? l->spc : 4096u / l->bps;
    uint64_t start = l->reserved + (uint64_t)FAT_COPIES * l->fat_sectors + l->root_sectors;
    if (start % align != 0) {
        l->reserved += align - (uint32_t)(start % align);
    }
    l->clusters = (uint32_t)((l->total - l->reserved - l->root_sectors - (uint64_t)FAT_COPIES * l->fat_sectors) / l->spc);
}

static int lay_out(const struct blockdev *dev, struct layout *l) {
    uint64_t bytes = dev->blocks * dev->block_size;
    uint32_t cluster;
    if (dev->block_size < 512u || dev->block_size > sizeof sec || bytes < FAT_MKFS_MIN_BYTES ||
        dev->blocks > 0xffffffffull) {
        return KERR_INVAL;
    }
    l->bps = dev->block_size;
    l->total = dev->blocks;
    l->fat32 = bytes >= FAT32_FROM_BYTES;
    cluster = l->fat32 ? fat32_cluster_bytes(bytes) : fat16_cluster_bytes(bytes, l->bps);
    l->spc = (cluster < l->bps ? l->bps : cluster) / l->bps;
    l->reserved = l->fat32 ? FAT32_RESERVED : 1u;
    l->root_sectors = l->fat32 ? 0 : FAT16_ROOT_ENTRIES * FAT_ENTRY / l->bps;
    size_the_tables(l);
    align_the_clusters(l);
    return l->fat32 || (l->clusters >= FAT16_CLUSTERS_MIN && l->clusters <= 65524u) ? KERR_OK
                                                                                   : KERR_INVAL;
}

/* A label as FAT stores it: eleven bytes, upper case, space-padded, a
 * character FAT cannot keep in a short name turned into '_'. */
static void store_label(uint8_t out[11], const char *label) {
    uint32_t n = 0;
    fill(out, ' ', 11);
    while (label != NULL && label[n] != '\0' && n < 11u) {
        char c = label[n];
        bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ' || c == '-' ||
                     c == '_';
        out[n++] = (uint8_t)(c >= 'a' && c <= 'z' ? c - 32 : (plain ? c : '_'));
    }
}

static bool has_label(const struct fat_mkfs_options *opt) {
    return opt->label != NULL && opt->label[0] != '\0';
}

/* The fields after the common ones: FAT32 has its own before them. */
static void boot_tail(uint8_t *at, const struct fat_mkfs_options *opt, const char *kind) {
    at[0] = 0x80u; /* the first fixed disk, as the BIOS numbered them */
    at[2] = 0x29u; /* the serial, label and type follow */
    fat_put32(at + 3u, opt->serial);
    store_label(at + 7u, has_label(opt) ? opt->label : "NO NAME");
    for (uint32_t i = 0; i < 8u; i++) {
        at[18u + i] = (uint8_t)kind[i];
    }
}

/* The fields every FAT boot sector starts with (the BIOS parameter block). */
static void boot_common(const struct layout *l, const struct fat_mkfs_options *opt) {
    static const char oem[8] = {'R', 'I', 'O', ' ', ' ', ' ', ' ', ' '};
    bool small = l->total < 65536u && !l->fat32;
    for (uint32_t i = 0; i < 8u; i++) {
        sec[3u + i] = (uint8_t)oem[i];
    }
    fat_put16(sec + FAT_BS_BYTES_PER_SECTOR, (uint16_t)l->bps);
    sec[FAT_BS_SECTORS_PER_CLUST] = (uint8_t)l->spc;
    fat_put16(sec + FAT_BS_RESERVED, (uint16_t)l->reserved);
    sec[FAT_BS_FATS] = FAT_COPIES;
    fat_put16(sec + FAT_BS_ROOT_ENTRIES, l->fat32 ? 0 : FAT16_ROOT_ENTRIES);
    fat_put16(sec + FAT_BS_SECTORS16, small ? (uint16_t)l->total : 0);
    sec[21] = FAT_MEDIA_FIXED;
    fat_put16(sec + FAT_BS_FAT_SECTORS16, l->fat32 ? 0 : (uint16_t)l->fat_sectors);
    fat_put16(sec + 24u, 63u); /* sectors a track and heads: what a BIOS */
    fat_put16(sec + 26u, 255u); /* pretends of a disk without either */
    fat_put32(sec + 28u, opt->hidden);
    fat_put32(sec + FAT_BS_SECTORS32, small ? 0 : (uint32_t)l->total);
}

static void boot_sector(const struct layout *l, const struct fat_mkfs_options *opt) {
    uint32_t code = l->fat32 ? 0x5au : 0x3eu;
    fill(sec, 0, l->bps);
    sec[0] = 0xebu; /* a jump over the fields, to `code` */
    sec[1] = (uint8_t)(code - 2u);
    sec[2] = 0x90u;
    boot_common(l, opt);
    if (l->fat32) {
        fat_put32(sec + FAT_BS32_FAT_SECTORS, l->fat_sectors);
        fat_put32(sec + FAT_BS32_ROOT_CLUSTER, 2u);
        fat_put16(sec + FAT_BS32_FSINFO, 1u);
        fat_put16(sec + 50u, FAT32_BACKUP_BOOT);
    }
    boot_tail(sec + (l->fat32 ? 64u : 36u), opt, l->fat32 ? "FAT32   " : "FAT16   ");
    sec[code] = 0xebu; /* booted from: stay here */
    sec[code + 1u] = 0xfeu;
    sec[FAT_BS_SIGNATURE] = 0x55u;
    sec[FAT_BS_SIGNATURE + 1u] = 0xaau;
}

/* FAT32's FSInfo: how many clusters are free (all but the root's) and
 * where to look for one. */
static void fsinfo_sector(const struct layout *l) {
    fill(sec, 0, l->bps);
    fat_put32(sec + FAT_FSI_LEAD, 0x41615252u);
    fat_put32(sec + FAT_FSI_STRUCT, 0x61417272u);
    fat_put32(sec + FAT_FSI_FREE, l->clusters - 1u);
    fat_put32(sec + FAT_FSI_NEXT, 3u);
    sec[FAT_BS_SIGNATURE] = 0x55u;
    sec[FAT_BS_SIGNATURE + 1u] = 0xaau;
}

/* A table's first sector: the two entries no cluster has, and on FAT32
 * the root directory's one cluster, which ends there. */
static void table_head(const struct layout *l) {
    fill(sec, 0, l->bps);
    if (l->fat32) {
        fat_put32(sec, 0x0fffff00u | FAT_MEDIA_FIXED);
        fat_put32(sec + 4u, 0x0fffffffu);
        fat_put32(sec + 8u, 0x0ffffff8u);
    } else {
        fat_put16(sec, (uint16_t)(0xff00u | FAT_MEDIA_FIXED));
        fat_put16(sec + 2u, 0xffffu);
    }
}

static void label_entry(const struct layout *l, const struct fat_mkfs_options *opt) {
    uint16_t time = 0, date = 0;
    fill(sec, 0, l->bps);
    store_label(sec, opt->label);
    sec[11] = FAT_ATTR_LABEL;
    fat_dos_time(opt->now_s, &time, &date);
    fat_put16(sec + 22u, time);
    fat_put16(sec + 24u, date);
}

static int put(const struct blockdev *dev, const struct layout *l, uint64_t sector) {
    return blockfill_put(dev, sector * l->bps, sec, l->bps);
}

static int write_headers(const struct blockdev *dev, const struct layout *l,
                         const struct fat_mkfs_options *opt) {
    int rc;
    boot_sector(l, opt);
    rc = put(dev, l, 0);
    if (rc == KERR_OK && l->fat32) {
        rc = put(dev, l, FAT32_BACKUP_BOOT);
    }
    if (rc != KERR_OK || !l->fat32) {
        return rc;
    }
    fsinfo_sector(l);
    rc = put(dev, l, 1);
    return rc != KERR_OK ? rc : put(dev, l, FAT32_BACKUP_BOOT + 1u);
}

int fat_mkfs(const struct blockdev *dev, const struct fat_mkfs_options *opt) {
    struct layout l = {0};
    uint64_t root, meta;
    int rc = lay_out(dev, &l);
    if (rc != KERR_OK) {
        return rc;
    }
    root = l.reserved + (uint64_t)FAT_COPIES * l.fat_sectors;
    meta = root + (l.fat32 ? l.spc : l.root_sectors);
    rc = blockfill_zero(dev, 0, meta * l.bps);
    rc = rc != KERR_OK ? rc : write_headers(dev, &l, opt);
    table_head(&l);
    rc = rc != KERR_OK ? rc : put(dev, &l, l.reserved);
    rc = rc != KERR_OK ? rc : put(dev, &l, l.reserved + l.fat_sectors);
    if (rc == KERR_OK && has_label(opt)) {
        label_entry(&l, opt);
        rc = put(dev, &l, root);
    }
    return rc != KERR_OK || dev->flush == NULL ? rc : dev->flush(dev->self);
}
