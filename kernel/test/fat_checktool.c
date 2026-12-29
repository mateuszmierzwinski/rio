/* fat_checktool — this kernel's FAT check on an image, and the damage it is
 * tested against (test/fat_check_test.sh; plan K10.10).
 *
 * Usage: fat_checktool <image> check | fix | break <how>
 *   check  — scan only: exit 0 clean, 2 something found
 *   fix    — scan and repair: exit 0 when everything found was repaired
 *   break  — damage the image one way, with the driver's own table code:
 *            lost    three clusters allocated that no file has
 *            differ  an entry of the second copy of the table changed
 *            size    "/long name file.txt" said to be longer than its chain
 *            long    the same file said to be ten bytes, its chain left
 *            cut     its chain's second cluster marked free
 *            cross   "/HELLO.TXT"'s chain led into that file's
 * What it found is printed, a line a kind. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/fat/fat_internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BS 512u
#define SLOTS 64u

static int image_fd = -1;
static uint8_t cache_mem[SLOTS * BS];
static struct fat fs;

static int img_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    return pread(image_fd, buf, (size_t)count * BS, (off_t)(lba * BS)) == (ssize_t)(count * BS) ? KERR_OK : KERR_IO;
}

static int img_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    return pwrite(image_fd, buf, (size_t)count * BS, (off_t)(lba * BS)) == (ssize_t)(count * BS) ? KERR_OK : KERR_IO;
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

static void must(int rc, const char *what) {
    if (rc != KERR_OK) {
        fprintf(stderr, "fat_checktool: %s failed: %d\n", what, rc);
        exit(1);
    }
}

static uint32_t next_of(uint32_t c) {
    uint32_t v = 0;
    must(fat_get(&fs, c, &v), "reading the table");
    return v;
}

static struct fat_node the_long_file(void) {
    struct fat_node n;
    must(fat_path_lookup(&fs, "/long name file.txt", &n), "finding the long file");
    return n;
}

/* The node's entry with another size. */
static void say_its_size_is(const struct fat_node *n, uint32_t size) {
    uint8_t word[4];
    fat_put32(word, size);
    must(fat_pwrite(&fs, n->entry + FAT_DE_SIZE, word, sizeof word), "writing the size");
}

static void lose_three_clusters(void) {
    uint32_t found[3], n = 0;
    for (uint32_t c = fs.clusters + 1u; c >= 2u && n < 3u; c--) {
        if (next_of(c) == FAT_CLUSTER_FREE) {
            found[n++] = c;
        }
    }
    must(n == 3u ? KERR_OK : KERR_NOSPC, "finding three free clusters");
    must(fat_set(&fs, found[0], found[1]), "linking");
    must(fat_set(&fs, found[1], found[2]), "linking");
    must(fat_set(&fs, found[2], fat_end_mark(&fs)), "ending");
}

static void make_the_copies_differ(void) {
    struct fat_node n = the_long_file();
    uint8_t word[4] = {0x34, 0x12, 0, 0};
    uint32_t width = fs.type == 32 ? 4u : 2u;
    must(fs.type != 12 && fs.fats > 1u ? KERR_OK : KERR_NOTSUP, "a second copy of a table of whole entries");
    must(fat_pwrite(&fs, fs.fat_start + fs.fat_bytes + (uint64_t)n.first * width, word, width), "writing the second copy");
}

static void break_it(const char *how) {
    struct fat_node n = the_long_file(), hello;
    if (strcmp(how, "lost") == 0) {
        lose_three_clusters();
    } else if (strcmp(how, "differ") == 0) {
        make_the_copies_differ();
    } else if (strcmp(how, "size") == 0) {
        say_its_size_is(&n, n.size + 3u * fs.cluster);
    } else if (strcmp(how, "long") == 0) {
        say_its_size_is(&n, 10u);
    } else if (strcmp(how, "cut") == 0) {
        must(fat_set(&fs, next_of(n.first), FAT_CLUSTER_FREE), "freeing the second cluster");
    } else if (strcmp(how, "cross") == 0) {
        must(fat_path_lookup(&fs, "/HELLO.TXT", &hello), "finding HELLO.TXT");
        must(fat_set(&fs, hello.first, next_of(n.first)), "crossing the chains");
    } else {
        fprintf(stderr, "fat_checktool: no such damage: %s\n", how);
        exit(1);
    }
}

static void progress(void *self, uint32_t permille, const char *what) {
    uint32_t *last = self;
    if (permille < *last) {
        fprintf(stderr, "fat_checktool: the progress went back, %u after %u (%s)\n", permille, *last, what);
        exit(1);
    }
    *last = permille;
}

static int check(bool fix) {
    static uint8_t arena[8u << 20];
    struct fat_check_report r;
    uint32_t last = 0;
    struct fat_check_opts o = {.fix = fix, .arena = arena, .arena_bytes = fat_check_arena(&fs), .progress = progress, .self = &last};
    int rc = o.arena_bytes <= sizeof arena ? fat_check(&fs, &o, &r) : KERR_NOMEM;
    printf("folders %u files %u\ntable_differs %u\nchains_cut %u\ncrossed %u\nsizes_wrong %u\nlost_chains %u\n"
           "lost_clusters %u\nfree_wrong %u\nfound %u\n",
           r.folders, r.files, r.table_differs, r.chains_cut, r.crossed, r.sizes_wrong, r.lost_chains, r.lost_clusters,
           r.free_wrong, fat_check_found(&r));
    must(last == 1000u || rc != KERR_OK ? KERR_OK : KERR_IO, "reaching the end of the progress");
    if (rc == KERR_UCLEAN) {
        return 2;
    }
    must(rc, fix ? "the repair" : "the check");
    return 0;
}

int main(int argc, char **argv) {
    static struct bcache cache;
    struct blockdev dev = {.read = img_read, .write = img_write, .flush = img_flush, .block_size = BS};
    int status = 0;
    if (argc < 3 || (strcmp(argv[2], "break") == 0 && argc != 4)) {
        fprintf(stderr, "usage: %s <image> check|fix|break <how>\n", argv[0]);
        return 1;
    }
    image_fd = open(argv[1], O_RDWR);
    dev.blocks = image_fd >= 0 ? (uint64_t)lseek(image_fd, 0, SEEK_END) / BS : 0;
    console_attach(&console);
    must(image_fd >= 0 ? KERR_OK : KERR_IO, "opening the image");
    must(bcache_init(&cache, &dev, cache_mem, SLOTS), "the cache");
    must(fat_mount(&fs, &cache), "mounting");
    if (strcmp(argv[2], "break") == 0) {
        break_it(argv[3]);
    } else {
        status = check(strcmp(argv[2], "fix") == 0);
    }
    if (strcmp(argv[2], "check") != 0) { /* a check writes nothing, the free count it keeps included */
        must(fat_flush(&fs), "flushing");
    }
    close(image_fd);
    return status;
}
