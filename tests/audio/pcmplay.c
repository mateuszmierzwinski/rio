/* pcmplay — plays a WAV file, or a tone, through /dev/pcm0 (plan E3.1).
 *
 *   pcmplay file.wav          16-bit PCM, mono or stereo, at a rate the jack takes
 *   pcmplay -tone <s> [hz]    a sine at -12 dBFS, 48 kHz (default 1000 Hz)
 *
 * It sets up a ring of four 10 ms periods, fills it, starts it, and refills each
 * period as the kernel says it was played. At the end it says how many frames
 * were played in how long — the rate the jack really ran at — and whether the
 * ring ever ran dry (an underrun). Hearing it is for a person at the board.
 * PCM_DEVICE in the environment names another output (/dev/pcm1: a USB sound
 * device, plan K10.2). */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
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
#define PCM_STATUS 0x80187004u

#define PERIODS 4u
#define PERIOD_MS 10u
#define TONE_AMPLITUDE 8000.0 /* of 32767: about -12 dBFS */

struct pcm_setup {
    uint32_t rate, period_frames, periods, frame_bytes;
};

struct pcm_status {
    uint64_t periods_played;
    uint32_t offset_bytes, state;
    uint64_t interrupts;
};

/* Where the samples come from: a WAV file's data, or a tone. */
struct source {
    FILE *wav;
    uint32_t channels;
    uint64_t frames_left;
    double hz, phase;
    uint32_t rate;
};

struct player {
    int fd;
    struct pcm_setup setup;
    uint32_t *ring;
    uint64_t written, data_end; /* periods written; the one after the last with data */
    uint32_t underruns;
};

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

/* The "fmt " chunk: PCM, 16 bits, one or two channels. */
static int take_format(struct source *s, const uint8_t *fmt, uint32_t bytes) {
    if (bytes < 16 || le16(fmt) != 1 || le16(fmt + 14) != 16) {
        fprintf(stderr, "pcmplay: only 16-bit PCM WAV files\n");
        return -1;
    }
    s->channels = le16(fmt + 2);
    s->rate = le32(fmt + 4);
    return s->channels == 1 || s->channels == 2 ? 0 : -1;
}

/* Walks the chunks to "data", taking "fmt " on the way. */
static int find_the_data(struct source *s) {
    uint8_t head[12], chunk[8], fmt[64];
    int have_format = -1;
    if (fread(head, 1, 12, s->wav) != 12 || memcmp(head, "RIFF", 4) != 0 || memcmp(head + 8, "WAVE", 4) != 0) {
        return -1;
    }
    while (fread(chunk, 1, 8, s->wav) == 8) {
        uint32_t bytes = le32(chunk + 4);
        if (memcmp(chunk, "data", 4) == 0) {
            s->frames_left = bytes / (2u * s->channels);
            return have_format;
        }
        if (memcmp(chunk, "fmt ", 4) == 0 && bytes <= sizeof fmt && fread(fmt, 1, bytes, s->wav) == bytes) {
            have_format = take_format(s, fmt, bytes);
        } else if (fseek(s->wav, (long)(bytes + (bytes & 1u)), SEEK_CUR) != 0) {
            return -1;
        }
    }
    return -1;
}

static uint32_t pair_of(int16_t left, int16_t right) {
    return (uint32_t)(uint16_t)left | (uint32_t)(uint16_t)right << 16;
}

/* One frame from the file, as a stereo pair; false at its end. */
static int next_from_the_file(struct source *s, uint32_t *pair) {
    uint8_t b[4];
    if (s->frames_left == 0 || fread(b, 2, s->channels, s->wav) != s->channels) {
        return 0;
    }
    s->frames_left--;
    *pair = s->channels == 2 ? pair_of((int16_t)le16(b), (int16_t)le16(b + 2))
                             : pair_of((int16_t)le16(b), (int16_t)le16(b));
    return 1;
}

static int next_of_the_tone(struct source *s, uint32_t *pair) {
    int16_t v;
    if (s->frames_left == 0) {
        return 0;
    }
    s->frames_left--;
    v = (int16_t)lrint(TONE_AMPLITUDE * sin(s->phase));
    s->phase += 2.0 * M_PI * s->hz / s->rate;
    if (s->phase > 2.0 * M_PI) {
        s->phase -= 2.0 * M_PI;
    }
    *pair = pair_of(v, v);
    return 1;
}

static int next_frame(struct source *s, uint32_t *pair) {
    return s->wav != NULL ? next_from_the_file(s, pair) : next_of_the_tone(s, pair);
}

/* The next period of the ring, from the source, silence past its end. */
static void fill_a_period(struct player *p, struct source *s) {
    uint32_t frames = p->setup.period_frames;
    uint32_t *at = p->ring + (p->written % p->setup.periods) * frames;
    int any = 0;
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t pair = 0;
        if (next_frame(s, &pair)) {
            any = 1;
        }
        at[i] = pair;
    }
    if (any) {
        p->data_end = p->written + 1u;
    }
    p->written++;
}

static int open_the_jack(struct player *p, uint32_t rate) {
    size_t bytes;
    const char *device = getenv("PCM_DEVICE") != NULL ? getenv("PCM_DEVICE") : "/dev/pcm0";
    p->fd = open(device, O_RDWR);
    if (p->fd < 0) {
        perror(device);
        return -1;
    }
    p->setup = (struct pcm_setup){.rate = rate, .period_frames = rate * PERIOD_MS / 1000u, .periods = PERIODS};
    if (ioctl(p->fd, PCM_SETUP, &p->setup) != 0) {
        fprintf(stderr, "pcmplay: the jack does not take %u Hz: %s\n", rate, strerror(errno));
        return -1;
    }
    bytes = (size_t)p->setup.periods * p->setup.period_frames * p->setup.frame_bytes;
    p->ring = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, p->fd, 0);
    if (p->ring == MAP_FAILED) {
        perror("pcmplay: mmap");
        return -1;
    }
    return 0;
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* Refills every period played since the last wake; a period played that was
 * not yet refilled is the ring having run dry. */
static void keep_it_fed(struct player *p, struct source *s, uint64_t played) {
    if (played > p->written) {
        p->underruns++;
        p->written = played;
    }
    while (p->written < played + p->setup.periods) {
        fill_a_period(p, s);
    }
}

/* What the kernel says at the end: its count, and how many of the DMA
 * controller's interrupts served it (the wakes came from those, not from a
 * reader looking). */
static int report_the_status(const struct player *p) {
    struct pcm_status st;
    if (ioctl(p->fd, PCM_STATUS, &st) != 0) {
        perror("pcmplay: status");
        return -1;
    }
    printf("pcmplay: the kernel counted %llu periods, %llu interrupts, state %u\n",
           (unsigned long long)st.periods_played, (unsigned long long)st.interrupts, st.state);
    return 0;
}

/* Waits on the kernel's count until every period with data was played. */
static int play(struct player *p, struct source *s, uint64_t *played) {
    *played = 0;
    while (p->written < p->setup.periods) {
        fill_a_period(p, s);
    }
    if (ioctl(p->fd, PCM_START, 0) != 0) {
        perror("pcmplay: start");
        return -1;
    }
    while (*played < p->data_end) {
        if (read(p->fd, played, sizeof *played) != (ssize_t)sizeof *played) {
            perror("pcmplay: read");
            return -1;
        }
        keep_it_fed(p, s, *played);
    }
    return report_the_status(p) == 0 ? ioctl(p->fd, PCM_STOP, 0) : -1;
}

static int open_the_source(struct source *s, int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "-tone") == 0) {
        s->rate = 48000u;
        s->hz = argc >= 4 ? atof(argv[3]) : 1000.0;
        s->frames_left = (uint64_t)(atof(argv[2]) * s->rate);
        return s->frames_left > 0 ? 0 : -1;
    }
    if (argc != 2) {
        return -1;
    }
    s->wav = fopen(argv[1], "rb");
    if (s->wav == NULL || find_the_data(s) != 0) {
        fprintf(stderr, "pcmplay: %s is not a WAV file this plays\n", argv[1]);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    struct source s = {0};
    struct player p = {.fd = -1};
    uint64_t played = 0;
    double from, took;
    if (open_the_source(&s, argc, argv) != 0) {
        fprintf(stderr, "usage: pcmplay file.wav | pcmplay -tone <seconds> [hz]\n");
        return 2;
    }
    if (open_the_jack(&p, s.rate) != 0) {
        return 1;
    }
    from = seconds_now();
    if (play(&p, &s, &played) != 0) {
        return 1;
    }
    took = seconds_now() - from;
    printf("pcmplay: %llu periods of %u frames in %.3f s: %.0f frames a second at %u Hz, %u underruns\n",
           (unsigned long long)played, p.setup.period_frames, took,
           (double)played * p.setup.period_frames / took, p.setup.rate, p.underruns);
    return p.underruns == 0 ? 0 : 1;
}
