/* areatest — named shared areas on the board (plan X1.4), from a member's
 * side and an attacker's. One program, copied to several paths so the policy
 * can name them differently (tests/areas/run_on_board.sh sets that up):
 *
 *   areatest rw <name>        a read-write member: attach, map, write a word
 *   areatest ro <name>        a read-only member: reading works, writing is refused
 *   areatest deny <name>      not a member (or a stale, tampered or loose file): refused
 *   areatest wake <name> <reader>
 *                             a writer wakes a separate program (the reader, a
 *                             read-only member) sleeping on a shared futex in the area
 *   areatest waitfor <name>   (the reader's half of wake)
 *   areatest past <name>      a mapping past the area's end is refused
 *   areatest policy-nobody    the policy cannot be written but by root
 *   areatest dropmapped <name> a mapping outlives its name being dropped
 *
 * Each check prints "ok" or "FAIL" and the program exits non-zero on a FAIL. */
#define _GNU_SOURCE /* mremap */
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SIZE 65536u
#define MAGIC 0xc0ffee42u
#define WORD_OFFSET 64u /* the futex word */

static int failures;

static void say(int held, const char *what) {
    printf("%s  %s\n", held ? "ok  " : "FAIL", what);
    failures += held ? 0 : 1;
}

static void device_of(const char *name, char *out, size_t room) {
    snprintf(out, room, "/dev/area/%s", name);
}

static int attach(const char *name, int flags) {
    char path[96];
    device_of(name, path, sizeof path);
    return open(path, flags | O_CLOEXEC);
}

static volatile uint32_t *map_bytes(int fd, int prot, size_t bytes) {
    void *p = mmap(NULL, bytes, prot, MAP_SHARED, fd, 0);
    return p == MAP_FAILED ? NULL : p;
}

static volatile uint32_t *map(int fd, int prot) {
    return map_bytes(fd, prot, SIZE);
}

static long futex(volatile uint32_t *word, int op, uint32_t value, const struct timespec *t) {
    return syscall(SYS_futex, word, op, value, t, NULL, 0); /* not private: shared across processes */
}

static void as_writer(const char *name) {
    int fd = attach(name, O_RDWR);
    volatile uint32_t *p = fd >= 0 ? map(fd, PROT_READ | PROT_WRITE) : NULL;
    say(fd >= 0, "a read-write member attaches");
    say(p != NULL, "and maps the area read-write");
    if (p != NULL) {
        p[2] = MAGIC;
        say(p[2] == MAGIC, "and writes into it");
    }
}

static void as_reader(const char *name) {
    int fd = attach(name, O_RDONLY);
    volatile uint32_t *p = fd >= 0 ? map(fd, PROT_READ) : NULL;
    say(fd >= 0 && p != NULL, "a read-only member attaches and maps");
    say(p != NULL && p[2] == MAGIC, "and sees what the writer wrote");
    say(attach(name, O_RDWR) < 0 && errno == EACCES, "a read-only member asking to write is refused (EACCES)");
    say(fd < 0 || map(fd, PROT_READ | PROT_WRITE) == NULL, "its descriptor cannot map writable");
}

static void as_stranger(const char *name) {
    say(attach(name, O_RDONLY) < 0 && errno == EACCES, "a program that is not a member is refused (EACCES)");
    say(attach(name, O_RDWR) < 0 && errno == EACCES, "nor for writing");
}

/* The reader's half: sleep on the word until it is no longer 0. */
static int wait_for(const char *name) {
    int fd = attach(name, O_RDONLY);
    volatile uint32_t *p = fd >= 0 ? map(fd, PROT_READ) : NULL;
    struct timespec limit = {5, 0};
    if (p == NULL) {
        return 2;
    }
    while (p[WORD_OFFSET / 4u] == 0) {
        if (futex(&p[WORD_OFFSET / 4u], FUTEX_WAIT, 0, &limit) != 0 && errno == ETIMEDOUT) {
            return 3;
        }
    }
    return 0;
}

static int64_t ms_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* A wait on the shared word that nobody wakes lasts its timeout and says so. For a day (2026-12-28)
 * every such wait came back at once as woken, and a program's window was never made. */
static void say_a_wait_lasts(volatile uint32_t *p) {
    struct timespec limit = {0, 300000000L};
    int64_t began = ms_now();
    long rc = futex(&p[WORD_OFFSET / 4u], FUTEX_WAIT, 0, &limit);
    int why = errno;
    say(rc != 0 && why == ETIMEDOUT, "a wait on the shared futex that nobody wakes ends by its timeout (ETIMEDOUT)");
    say(ms_now() - began >= 250, "and lasts it (0.3 s)");
}

static void wake(const char *name, const char *reader) {
    int fd = attach(name, O_RDWR), status = -1;
    volatile uint32_t *p = fd >= 0 ? map(fd, PROT_READ | PROT_WRITE) : NULL;
    pid_t child;
    long woken = 0;
    if (p == NULL) {
        say(0, "the writer maps the area for the wake");
        return;
    }
    p[WORD_OFFSET / 4u] = 0;
    say_a_wait_lasts(p);
    child = fork();
    if (child == 0) {
        execl(reader, reader, "waitfor", name, (char *)NULL);
        _exit(4);
    }
    usleep(500000); /* the reader is asleep on the word by now */
    p[WORD_OFFSET / 4u] = 1;
    woken = futex(&p[WORD_OFFSET / 4u], FUTEX_WAKE, 1, NULL);
    waitpid(child, &status, 0);
    say(woken == 1, "a shared futex in the area wakes the other program (1 woken)");
    say(WIFEXITED(status) && WEXITSTATUS(status) == 0, "which saw the word change and ended clean");
}

static void past_the_end(const char *name) {
    int fd = attach(name, O_RDWR);
    void *p = fd >= 0 ? mmap(NULL, SIZE + 4096u, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    say(fd >= 0 && p == MAP_FAILED, "a mapping past the area's end is refused");
    p = fd >= 0 ? mmap(NULL, SIZE, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    say(p != MAP_FAILED && mremap(p, SIZE, SIZE + 4096u, MREMAP_MAYMOVE) == MAP_FAILED,
        "nor can a mapping of it be grown past the end by mremap");
    if (p != MAP_FAILED) {
        munmap(p, SIZE);
    }
    p = fd >= 0 ? mmap(NULL, 4096, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0) : MAP_FAILED;
    say(p == MAP_FAILED, "an executable mapping is refused");
}

static void policy_as_nobody(void) {
    pid_t child = fork();
    int status = -1;
    if (child == 0) {
        if (setgid(65534) != 0 || setuid(65534) != 0) {
            _exit(2);
        }
        _exit(open("/dev/area-policy", O_WRONLY) < 0 && errno == EACCES ? 0 : 1);
    }
    waitpid(child, &status, 0);
    say(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the policy cannot be opened but by root (EACCES)");
}

static void drop_while_mapped(const char *name) {
    int fd = attach(name, O_RDWR), policy = open("/dev/area-policy", O_WRONLY);
    volatile uint32_t *p = fd >= 0 ? map_bytes(fd, PROT_READ | PROT_WRITE, 4096) : NULL; /* test.drop is 4 KiB */
    char line[96];
    int n = snprintf(line, sizeof line, "drop %s\n", name);
    say(p != NULL && policy >= 0, "mapped, and the policy open (as root)");
    say(policy >= 0 && write(policy, line, (size_t)n) == n, "the name is dropped while mapped");
    if (p != NULL) {
        p[3] = MAGIC;
        say(p[3] == MAGIC, "the mapping is still memory, kept");
    }
    say(attach(name, O_RDONLY) < 0 && errno == ENOENT, "a dropped name refuses new opens (ENOENT)");
    say(policy >= 0 && write(policy, "area BAD size=1 ro=/x\n", 22) < 0 && errno == EINVAL,
        "a malformed policy line is refused (EINVAL)");
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "", *name = argc > 2 ? argv[2] : "test.shared";
    if (strcmp(what, "waitfor") == 0) {
        return wait_for(name);
    }
    if (strcmp(what, "rw") == 0) as_writer(name);
    else if (strcmp(what, "ro") == 0) as_reader(name);
    else if (strcmp(what, "deny") == 0) as_stranger(name);
    else if (strcmp(what, "wake") == 0 && argc > 3) wake(name, argv[3]);
    else if (strcmp(what, "past") == 0) past_the_end(name);
    else if (strcmp(what, "policy-nobody") == 0) policy_as_nobody();
    else if (strcmp(what, "dropmapped") == 0) drop_while_mapped(name);
    else {
        fprintf(stderr, "usage: areatest rw|ro|deny|wake|past|policy-nobody|dropmapped [name] [reader]\n");
        return 2;
    }
    return failures != 0;
}
