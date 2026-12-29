/* pcmrec — records from a microphone (/dev/mic1, a USB sound device's: plan
 * K10.2) into a WAV file, and says how loud it was.
 *
 *   pcmrec <seconds> <file.wav> [rate]
 *
 * PCM_DEVICE in the environment names another microphone. The rate is tried
 * as given, or each of 48000, 44100, 32000 and 16000 until the device takes
 * one. The ring is the same as playing's (kernel/pcmdev.h), read instead of
 * written: each period the kernel says was recorded is copied out. At the
 * end: the frames a second it really ran at, and the loudest sample, which
 * is 0 for a microphone that gave silence. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define PCM_SETUP 0x40107001u
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define PERIODS 8u
#define PERIOD_MS 10u

struct pcm_setup {
    uint32_t rate, period_frames, periods, frame_bytes;
};

struct recorder {
    int fd;
    struct pcm_setup setup;
    const int16_t *ring;
    FILE *wav;
    uint64_t taken; /* periods copied out */
    int loudest;
};

static void put32(FILE *f, uint32_t v) {
    fputc((int)(v & 0xffu), f), fputc((int)(v >> 8 & 0xffu), f), fputc((int)(v >> 16 & 0xffu), f), fputc((int)(v >> 24), f);
}

/* The WAV header for `frames` of 16-bit stereo. */
static void write_the_header(FILE *f, uint32_t rate, uint32_t frames) {
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f), put32(f, 36u + frames * 4u), fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16u), put32(f, 1u | 2u << 16), put32(f, rate), put32(f, rate * 4u), put32(f, 4u | 16u << 16);
    fwrite("data", 1, 4, f), put32(f, frames * 4u);
}

/* The device set up at `rate`, or at the first of the usual rates it takes. */
static int set_it_up(struct recorder *r, uint32_t rate) {
    static const uint32_t usual[] = {48000, 44100, 32000, 16000};
    for (uint32_t i = 0; i < sizeof usual / sizeof usual[0]; i++) {
        uint32_t tried = rate != 0 ? rate : usual[i];
        r->setup = (struct pcm_setup){.rate = tried, .period_frames = tried * PERIOD_MS / 1000u, .periods = PERIODS};
        if (ioctl(r->fd, PCM_SETUP, &r->setup) == 0) {
            return 0;
        }
        if (rate != 0) {
            break;
        }
    }
    return -1;
}

static int open_the_microphone(struct recorder *r, uint32_t rate) {
    const char *device = getenv("PCM_DEVICE") != NULL ? getenv("PCM_DEVICE") : "/dev/mic1";
    r->fd = open(device, O_RDWR);
    if (r->fd < 0 || set_it_up(r, rate) != 0) {
        fprintf(stderr, "pcmrec: %s: %s\n", device, strerror(errno));
        return -1;
    }
    r->ring = mmap(NULL, (size_t)PERIODS * r->setup.period_frames * 4u, PROT_READ, MAP_SHARED, r->fd, 0);
    return r->ring == MAP_FAILED ? -1 : 0;
}

/* One recorded period copied to the file, its loudest sample noted. */
static void take_a_period(struct recorder *r) {
    const int16_t *at = r->ring + (r->taken % PERIODS) * r->setup.period_frames * 2u;
    for (uint32_t i = 0; i < r->setup.period_frames * 2u; i++) {
        int v = at[i] < 0 ? -at[i] : at[i];
        r->loudest = v > r->loudest ? v : r->loudest;
    }
    fwrite(at, 4, r->setup.period_frames, r->wav);
    r->taken++;
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* Records `wanted` periods; 0, or -1 said. */
static int record(struct recorder *r, uint64_t wanted) {
    uint64_t recorded = 0;
    if (ioctl(r->fd, PCM_START, 0) != 0) {
        perror("pcmrec: start");
        return -1;
    }
    while (r->taken < wanted) {
        if (read(r->fd, &recorded, sizeof recorded) != (ssize_t)sizeof recorded) {
            perror("pcmrec: read");
            return -1;
        }
        if (recorded > r->taken + PERIODS) {
            r->taken = recorded - PERIODS; /* it ran ahead of us: what was overwritten is skipped */
        }
        while (r->taken < recorded && r->taken < wanted) {
            take_a_period(r);
        }
    }
    return ioctl(r->fd, PCM_STOP, 0);
}

int main(int argc, char **argv) {
    struct recorder r = {.fd = -1};
    double from, took;
    uint64_t wanted;
    if (argc < 3 || atof(argv[1]) <= 0.0) {
        fprintf(stderr, "usage: pcmrec <seconds> <file.wav> [rate]\n");
        return 2;
    }
    r.wav = fopen(argv[2], "wb");
    if (r.wav == NULL || open_the_microphone(&r, argc >= 4 ? (uint32_t)atoi(argv[3]) : 0u) != 0) {
        return 1;
    }
    wanted = (uint64_t)(atof(argv[1]) * 1000.0 / PERIOD_MS);
    write_the_header(r.wav, r.setup.rate, 0);
    from = seconds_now();
    if (record(&r, wanted) != 0) {
        return 1;
    }
    took = seconds_now() - from;
    write_the_header(r.wav, r.setup.rate, (uint32_t)(r.taken * r.setup.period_frames));
    fclose(r.wav);
    printf("pcmrec: %llu periods of %u frames in %.3f s: %.0f frames a second at %u Hz, loudest sample %d of 32767\n",
           (unsigned long long)r.taken, r.setup.period_frames, took, (double)r.taken * r.setup.period_frames / took,
           r.setup.rate, r.loudest);
    return 0;
}
