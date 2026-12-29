/* mkfs_check — lays partition tables and filesystems on an image file
 * with this kernel's own makers, so the vendors' tools can judge them
 * (test/mkfs_test.sh).
 *
 * Usage: mkfs_check <image> <step> [arguments]
 *   table gpt|dos <n>      a table of n equal partitions (0: one over the disk)
 *   clear                  the table taken off
 *   list                   what this kernel's reader finds: kind, then first/sectors/type
 *   fat <part> <label>     FAT on partition <part> (1-based; 0: the whole image)
 *   xfs <part> <label>     XFS likewise
 * Exits 0 when the step succeeded. */
#include "core/blockdev.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/fat/fat.h"
#include "core/partition.h"
#include "core/parttable.h"
#include "core/xfs/xfs.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512u
#define NOW 1798502400u /* 2026-12-29 */

static int image_fd = -1;

static int img_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    return pread(image_fd, buf, (size_t)count * SECTOR, (off_t)(lba * SECTOR)) ==
                   (ssize_t)(count * SECTOR)
               ? KERR_OK
               : KERR_IO;
}

static int img_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    return pwrite(image_fd, buf, (size_t)count * SECTOR, (off_t)(lba * SECTOR)) ==
                   (ssize_t)(count * SECTOR)
               ? KERR_OK
               : KERR_IO;
}

static int img_flush(void *self) {
    (void)self;
    return KERR_OK;
}

static void to_stderr(void *self, const char *buf, size_t len) {
    (void)self;
    (void)fwrite(buf, 1, len, stderr);
}

static const struct console_port console = {.write = to_stderr, .self = NULL};
static struct blockdev disk = {.read = img_read, .write = img_write, .flush = img_flush,
                               .block_size = SECTOR};
static uint8_t random_bytes[PARTTABLE_RANDOM_BYTES];

static void must(int rc, const char *what) {
    if (rc != KERR_OK) {
        fprintf(stderr, "mkfs_check: %s failed: %d\n", what, rc);
        exit(1);
    }
}

static enum partition_table kind_named(const char *name) {
    return strcmp(name, "gpt") == 0 ? PARTITION_TABLE_GPT : PARTITION_TABLE_DOS;
}

static void make_table(const char *kind, uint32_t n) {
    struct parttable t;
    must(parttable_whole(kind_named(kind), &disk, false, &t), "sizing the table");
    if (n > 1u) {
        uint64_t each = t.part[0].sectors / n / 2048u * 2048u;
        t.count = n;
        for (uint32_t i = 0; i < n; i++) {
            t.part[i] = (struct partition){.first = t.part[0].first + i * each, .sectors = each,
                                           .present = true, .fat = (i & 1u) != 0};
        }
    }
    must(parttable_write(&disk, &t, random_bytes), "writing the table");
}

static void list_table(void) {
    struct partition parts[PARTITION_MAX];
    enum partition_table kind;
    uint32_t found = 0;
    static const char *const names[] = {"none", "dos", "gpt"};
    must(partition_scan_table(&disk, parts, PARTITION_MAX, &found, &kind), "reading the table");
    printf("%s\n", names[kind]);
    for (uint32_t i = 0; i < found; i++) {
        printf("%llu %llu %s\n", (unsigned long long)parts[i].first,
               (unsigned long long)parts[i].sectors, parts[i].fat ? "fat" : "linux");
    }
}

/* Partition `n` of the image as a device, or the image itself for 0. */
static struct blockdev target(uint32_t n, uint64_t *first) {
    static struct partition parts[PARTITION_MAX];
    static struct partdev state;
    struct blockdev out = disk;
    uint32_t found = partition_scan(&disk, parts, PARTITION_MAX);
    *first = 0;
    if (n != 0) {
        if (n > found) {
            must(KERR_NOENT, "finding the partition");
        }
        must(partition_wrap(&disk, &parts[n - 1u], &state, &out), "wrapping the partition");
        *first = parts[n - 1u].first;
    }
    return out;
}

static void make_fat(uint32_t n, const char *label) {
    uint64_t first;
    struct blockdev dev = target(n, &first);
    struct fat_mkfs_options opt = {.label = label, .serial = 0x166caf3eu, .hidden = (uint32_t)first,
                                   .now_s = NOW};
    must(fat_mkfs(&dev, &opt), "making the FAT volume");
    if (n != 0) {
        must(parttable_set_fat(&disk, first, true), "recording the type");
    }
}

static void make_xfs(uint32_t n, const char *label) {
    uint64_t first;
    struct blockdev dev = target(n, &first);
    struct xfs_mkfs_options opt = {.label = label, .now_s = NOW};
    for (uint32_t i = 0; i < sizeof opt.random; i++) {
        opt.random[i] = (uint8_t)(0x5au + i * 7u);
    }
    must(xfs_mkfs(&dev, &opt), "making the XFS volume");
    if (n != 0) {
        must(parttable_set_fat(&disk, first, false), "recording the type");
    }
}

int main(int argc, char **argv) {
    struct stat st;
    if (argc < 3 || (image_fd = open(argv[1], O_RDWR)) < 0 || fstat(image_fd, &st) != 0) {
        fprintf(stderr, "usage: %s <image> table|clear|list|fat|xfs ...\n", argv[0]);
        return 2;
    }
    console_attach(&console);
    disk.blocks = (uint64_t)st.st_size / SECTOR;
    for (uint32_t i = 0; i < sizeof random_bytes; i++) {
        random_bytes[i] = (uint8_t)(i * 37u + 11u);
    }
    if (strcmp(argv[2], "table") == 0 && argc == 5) {
        make_table(argv[3], (uint32_t)atoi(argv[4]));
    } else if (strcmp(argv[2], "clear") == 0) {
        must(parttable_clear(&disk), "clearing the table");
    } else if (strcmp(argv[2], "list") == 0) {
        list_table();
    } else if (strcmp(argv[2], "fat") == 0 && argc == 5) {
        make_fat((uint32_t)atoi(argv[3]), argv[4]);
    } else if (strcmp(argv[2], "xfs") == 0 && argc == 5) {
        make_xfs((uint32_t)atoi(argv[3]), argv[4]);
    } else {
        return 2;
    }
    return 0;
}
