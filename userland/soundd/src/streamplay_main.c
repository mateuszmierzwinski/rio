/* streamplay — a tone through soundd, as a program plays (plan E3.2): it
 * attaches to the streams area, claims a slot and writes a sine at its own
 * rate (44.1 kHz is resampled by the server). Two at once is E3.2's test.
 *
 *   streamplay [-f hz] [-s seconds] [-r rate] [-g gain] */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "stream_client.h"

#define CHUNK 512u

struct options {
    double hz, seconds, gain;
    unsigned rate;
};

static void usage(void) {
    fprintf(stderr, "usage: streamplay [-f hz] [-s seconds] [-r rate] [-g gain]\n"
                    "  A tone through soundd's streams. defaults: -f 440 -s 5 -r 48000 -g 0.5\n");
}

static double number(const char *text) {
    char *end = NULL;
    double v = strtod(text, &end);
    return end != text && *end == '\0' && v > 0.0 && v < 1e7 ? v : -1.0;
}

static int parse(int argc, char **argv, struct options *o) {
    int c;
    *o = (struct options){440.0, 5.0, 0.5, 48000u};
    while ((c = getopt(argc, argv, "f:s:r:g:h")) != -1) {
        switch (c) {
        case 'f': o->hz = number(optarg); break;
        case 's': o->seconds = number(optarg); break;
        case 'r': o->rate = (unsigned)number(optarg); break;
        case 'g': o->gain = number(optarg); break;
        default: return -1;
        }
    }
    return optind == argc && o->hz > 0 && o->seconds > 0 && o->gain > 0 && o->gain <= 1.0 && o->rate > 0 ? 0 : -1;
}

/* The next CHUNK frames of the tone, mono. */
static void tone(int16_t *out, double *phase, double step) {
    for (unsigned i = 0; i < CHUNK; i++) {
        out[i] = (int16_t)lrint(16000.0 * sin(*phase));
        *phase += step;
        *phase -= *phase > 6.283185307179586 ? 6.283185307179586 : 0.0;
    }
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int main(int argc, char **argv) {
    struct options o;
    struct stream_client c;
    int16_t buf[CHUNK];
    double phase = 0.0, from;
    unsigned long long frames = 0, total;
    if (parse(argc, argv, &o) != 0) {
        usage();
        return 2;
    }
    if (stream_open(&c, STREAMS_DEVICE, o.rate, 1, (float)o.gain) != 0) {
        fprintf(stderr, "streamplay: %s: %s\n", STREAMS_DEVICE, strerror(errno));
        return 1;
    }
    total = (unsigned long long)(o.seconds * o.rate);
    from = now();
    for (; frames < total; frames += CHUNK) {
        tone(buf, &phase, 6.283185307179586 * o.hz / o.rate);
        if (stream_write(&c, buf, CHUNK) != 0) {
            fprintf(stderr, "streamplay: the server went away\n");
            break;
        }
    }
    stream_drain(&c, 1.0);
    printf("streamplay: %llu frames at %u Hz in %.2f s (%.0f a second)\n", frames, o.rate, now() - from,
           (double)frames / (now() - from));
    stream_close(&c);
    return 0;
}
