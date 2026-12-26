/* bigrun: a private mapping of a large file while free memory is in pieces.
 *
 * Two files are written a page at a time in turn, so their cached pages
 * alternate in memory; one is removed, which frees every other frame. Much
 * is free then and no run of it is long. A 256 MiB file mapped privately
 * needs a run of that length (the kernel keeps a mapped file as one), which
 * is there only once the other file's clean pages are given up.
 *
 * `bigrun <directory> own` breaks memory up with the program's own pages
 * instead: nearly all free memory mapped and touched, then every other
 * 256 KiB given back. Nothing can be given up to make a run then: the file
 * must be kept in frames that do not follow each other.
 *
 * Exit 0 when the mapping works and reads what was written. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096u
#define TARGET_BYTES (256u << 20)
#define LEAVE_FREE_KB (192u << 10)
#define CHECK_EVERY_PAGES 4096u

static char path_kept[300], path_gone[300], path_target[300];

/* A number from a `/proc` file's "name: value" line; 0 when it has none. */
static unsigned long long proc_value(const char *file, const char *name) {
    char text[4096];
    const char *at;
    int fd = open(file, O_RDONLY);
    ssize_t n = fd < 0 ? -1 : read(fd, text, sizeof text - 1);
    if (fd >= 0) {
        close(fd);
    }
    if (n <= 0) {
        return 0;
    }
    text[n] = 0;
    at = strstr(text, name);
    return at == NULL ? 0 : strtoull(at + strlen(name), NULL, 10);
}

static void fill(char *page, unsigned long long number) {
    for (unsigned i = 0; i < PAGE / sizeof number; i++) {
        memcpy(page + i * sizeof number, &number, sizeof number);
    }
}

static int write_target(void) {
    char page[PAGE];
    int fd = open(path_target, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    for (unsigned long long i = 0; fd >= 0 && i < TARGET_BYTES / PAGE; i++) {
        fill(page, i);
        if (write(fd, page, PAGE) != (ssize_t)PAGE) {
            return -1;
        }
    }
    if (fd < 0 || fsync(fd) != 0 || close(fd) != 0) {
        perror("bigrun: writing the large file");
        return -1;
    }
    return 0;
}

/* Pages to the two files in turn until little is free. The count written. */
static long long write_in_turn(int kept, int gone) {
    char page[PAGE];
    long long pages = 0;
    memset(page, 0x5a, sizeof page);
    for (;;) {
        if (pages % CHECK_EVERY_PAGES == 0 && proc_value("/proc/meminfo", "MemFree:") < LEAVE_FREE_KB) {
            return pages;
        }
        if (write(kept, page, PAGE) != (ssize_t)PAGE || write(gone, page, PAGE) != (ssize_t)PAGE) {
            return -1;
        }
        pages++;
    }
}

static int fragment_memory(void) {
    int kept = open(path_kept, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    int gone = open(path_gone, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    long long pages = kept < 0 || gone < 0 ? -1 : write_in_turn(kept, gone);
    if (pages < 0 || fsync(kept) != 0 || fsync(gone) != 0) {
        perror("bigrun: writing the two files");
        return -1;
    }
    close(gone);
    unlink(path_gone);
    close(kept);
    printf("bigrun: %lld pages to each file, MemFree %llu kB after one was removed\n", pages,
           proc_value("/proc/meminfo", "MemFree:"));
    return 0;
}

#define BLOCK (256u << 10)

/* Nearly all free memory as this program's own, then every other block of
 * it given back: what is free afterwards is in 256 KiB pieces. */
static int fragment_with_own_memory(void) {
    unsigned long long free_kb = proc_value("/proc/meminfo", "MemFree:");
    size_t bytes = free_kb > LEAVE_FREE_KB ? (size_t)(free_kb - LEAVE_FREE_KB) * 1024u / (2u * BLOCK) * (2u * BLOCK) : 0;
    char *all = bytes != 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    if (all == MAP_FAILED) {
        perror("bigrun: the program's own memory");
        return -1;
    }
    for (size_t at = 0; at < bytes; at += PAGE) {
        all[at] = 1;
    }
    for (size_t at = 0; at < bytes; at += 2u * BLOCK) {
        munmap(all + at, BLOCK);
    }
    printf("bigrun: %zu MiB of its own touched, every other 256 KiB given back, MemFree %llu kB\n", bytes >> 20,
           proc_value("/proc/meminfo", "MemFree:"));
    return 0;
}

static int map_and_check(void) {
    int fd = open(path_target, O_RDONLY);
    const unsigned long long *words = mmap(NULL, TARGET_BYTES, PROT_READ, MAP_PRIVATE, fd, 0);
    if (fd < 0 || words == MAP_FAILED) {
        perror("bigrun: mmap of the large file");
        return 1;
    }
    for (unsigned long long i = 0; i < TARGET_BYTES / PAGE; i += 97) {
        if (words[i * (PAGE / sizeof *words)] != i) {
            printf("bigrun: page %llu holds another page's bytes\n", i);
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/root";
    unsigned long long before = proc_value("/proc/filecache", "runs_made_room_for:");
    unsigned long long spread = proc_value("/proc/filecache", "files_spread:");
    int own = argc > 2 && strcmp(argv[2], "own") == 0, rc;
    snprintf(path_kept, sizeof path_kept, "%s/.bigrun.kept", dir);
    snprintf(path_gone, sizeof path_gone, "%s/.bigrun.gone", dir);
    snprintf(path_target, sizeof path_target, "%s/.bigrun.target", dir);
    rc = write_target() != 0 || (own ? fragment_with_own_memory() : fragment_memory()) != 0 ? 2 : map_and_check();
    unlink(path_kept);
    unlink(path_gone);
    unlink(path_target);
    printf("bigrun: %s (runs_made_room_for %llu -> %llu, files_spread %llu -> %llu)\n", rc == 0 ? "ok" : "FAILED",
           before, proc_value("/proc/filecache", "runs_made_room_for:"), spread,
           proc_value("/proc/filecache", "files_spread:"));
    return rc;
}
