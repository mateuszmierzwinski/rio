/* pcmhostile — /dev/pcm0 from an attacker's side, on the board (plan E3.1).
 *
 * The checks a host test cannot make: the device's answers to a hostile
 * holder. Each line says what was tried and whether it was refused, and the
 * program exits non-zero if anything was not. The class is ALSA's PCM bugs:
 * a second holder, calls out of order, shapes and rates taken on trust, a
 * mapping reaching past the ring (where the DMA list could be), a ring set up
 * again while still mapped (CVE-2022-1048's use after free), a holder that
 * dies while it plays, and an unprivileged opener. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PCM_SETUP 0x40107001u
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define PAGE 4096u

struct pcm_setup {
    uint32_t rate, period_frames, periods, frame_bytes;
};

static int failures;

static void say(int held, const char *what) {
    printf("%s  %s\n", held ? "ok  " : "FAIL", what);
    failures += held ? 0 : 1;
}

static int jack(void) {
    return open("/dev/pcm0", O_RDWR);
}

static int set_up(int fd, uint32_t rate, uint32_t frames, uint32_t periods) {
    struct pcm_setup s = {.rate = rate, .period_frames = frames, .periods = periods};
    return ioctl(fd, PCM_SETUP, &s) == 0 ? 0 : errno;
}

static void second_holder_and_order(int fd) {
    int other = jack();
    uint64_t n;
    say(other < 0 && errno == EBUSY, "a second open is refused (EBUSY)");
    if (other >= 0) {
        close(other);
    }
    say(ioctl(fd, PCM_START, 0) != 0 && errno == EINVAL, "start before setup is refused (EINVAL)");
    say(read(fd, &n, sizeof n) < 0 && errno == EINVAL, "a read with nothing running is refused (EINVAL)");
    say(ioctl(fd, PCM_SETUP, (void *)8) != 0 && errno == EFAULT, "setup from a bad pointer is refused (EFAULT)");
}

static void hostile_shapes(int fd) {
    say(set_up(fd, 48000u, 0x40000000u, 4u) == EINVAL, "a ring whose size overflows is refused");
    say(set_up(fd, 48000u, 480u, 0u) == EINVAL, "no periods is refused");
    say(set_up(fd, 48000u, 480u, 1000u) == EINVAL, "too many periods is refused");
    say(set_up(fd, 0u, 480u, 4u) == EINVAL, "a rate of 0 is refused");
    say(set_up(fd, 44100u, 441u, 4u) == EINVAL, "a rate the jack cannot make is refused");
    say(set_up(fd, 48000u, 480u, 4u) == 0, "a sane ring is taken");
}

/* A page past the ring, mapped or touched, must never be had: the mapping is
 * refused, or the touch kills the child that tries. */
static void past_the_ring(int fd) {
    void *at = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, fd, 2u * PAGE); /* the ring is 7680 bytes */
    pid_t child;
    int status = 0;
    say(at == MAP_FAILED, "a mapping wholly past the ring is refused");
    at = mmap(NULL, 4u * PAGE, PROT_READ, MAP_SHARED, fd, 0);
    if (at == MAP_FAILED) {
        say(1, "a mapping running past the ring is refused");
        return;
    }
    child = fork();
    if (child == 0) {
        _exit((int)((volatile uint8_t *)at)[3u * PAGE]);
    }
    waitpid(child, &status, 0);
    say(WIFSIGNALED(status), "a touch past the ring kills the toucher");
    munmap(at, 4u * PAGE);
}

/* Mapped, played, set up again (the old ring freed by the device), and the
 * old mapping written: it must still be memory of its own, not whatever the
 * device's memory became. Then the new ring plays. */
static void set_up_again_while_mapped(int fd) {
    uint32_t *old = mmap(NULL, 7680u, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    uint64_t n = 0;
    say(old != MAP_FAILED, "the ring maps");
    if (old == MAP_FAILED) {
        return;
    }
    say(ioctl(fd, PCM_START, 0) == 0 && ioctl(fd, PCM_SETUP, &(struct pcm_setup){48000u, 480u, 4u, 0u}) != 0 &&
            errno == EBUSY, "setup while running is refused (EBUSY)");
    say(read(fd, &(uint8_t[4]){0}, 4) < 0 && errno == EINVAL, "a read of under 8 bytes is refused");
    say(read(fd, &n, sizeof n) == (ssize_t)sizeof n && n >= 1u, "a read waits for a period and counts it");
    ioctl(fd, PCM_STOP, 0);
    say(set_up(fd, 16000u, 160u, 2u) == 0, "set up again while the old ring is mapped");
    memset(old, 0x5a, 7680u);
    say(old[1919] == 0x5a5a5a5au, "the old mapping is still memory of its own");
    munmap(old, 7680u);
    say(ioctl(fd, PCM_START, 0) == 0 && read(fd, &n, sizeof n) == (ssize_t)sizeof n, "the new ring plays");
    ioctl(fd, PCM_STOP, 0);
}

/* A holder that dies while it plays: the jack must wind down and be free. */
static void holder_dies_playing(void) {
    pid_t child = fork();
    int status = 0, fd;
    if (child == 0) {
        int mine = jack();
        if (mine < 0 || set_up(mine, 48000u, 480u, 4u) != 0 || ioctl(mine, PCM_START, 0) != 0) {
            _exit(1);
        }
        kill(getpid(), SIGKILL);
    }
    waitpid(child, &status, 0);
    fd = jack();
    say(WIFSIGNALED(status) && fd >= 0 && set_up(fd, 48000u, 480u, 4u) == 0 && ioctl(fd, PCM_START, 0) == 0,
        "after a holder killed while playing, the jack opens and plays again");
    if (fd >= 0) {
        ioctl(fd, PCM_STOP, 0);
        close(fd);
    }
}

static void unprivileged_opener(void) {
    pid_t child = fork();
    int status = 0;
    if (child == 0) {
        if (setgid(65534) != 0 || setuid(65534) != 0) {
            _exit(2);
        }
        _exit(jack() < 0 && errno == EACCES ? 0 : 1);
    }
    waitpid(child, &status, 0);
    say(WIFEXITED(status) && WEXITSTATUS(status) == 0, "an unprivileged open is refused (EACCES)");
}

int main(void) {
    int fd = jack();
    if (fd < 0) {
        perror("pcmhostile: /dev/pcm0");
        return 2;
    }
    second_holder_and_order(fd);
    hostile_shapes(fd);
    past_the_ring(fd);
    set_up_again_while_mapped(fd);
    close(fd);
    holder_dies_playing();
    unprivileged_opener();
    printf("pcmhostile: %d of the checks failed\n", failures);
    return failures == 0 ? 0 : 1;
}
