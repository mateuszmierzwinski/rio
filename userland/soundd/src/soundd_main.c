/* soundd — RIO's sound server (plan E3.2). For now it drives one device with
 * its own test tone through the device's chain, which is what the E3.2 soak
 * measures; programs' streams join when named shared areas exist (X1.4).
 *
 *   soundd [-d /dev/pcm0] [-s seconds] [-a algorithm|none] [-f hz] [-p frames] [-n periods] */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "device_pcm.h"
#include "engine.h"
#include "source_tone.h"
#include "stage_audiologic.h"
#include "stage_gain.h"

struct options {
    const char *device, *algorithm;
    double seconds, hz;
    uint32_t period_frames, periods;
};

static struct engine engine; /* 128 KiB of buffers: not on the stack */

static void usage(void) {
    fprintf(stderr, "usage: soundd [-d device] [-s seconds] [-a algorithm|none] [-f hz] [-p period frames] [-n periods]\n"
                    "  RIO's sound server: a test tone through the device's chain, for now.\n"
                    "  defaults: -d /dev/pcm0 -s 10 -a matrix_surround -f 440 -p 480 -n 4\n");
}

/* A positive number, or 0 for one that is not. */
static double positive(const char *text) {
    char *end = NULL;
    double v = strtod(text, &end);
    return end != text && *end == '\0' && v > 0.0 && v < 1e9 ? v : 0.0;
}

static int parse(int argc, char **argv, struct options *o) {
    int c;
    *o = (struct options){"/dev/pcm0", "matrix_surround", 10.0, 440.0, 480u, 4u};
    while ((c = getopt(argc, argv, "d:s:a:f:p:n:h")) != -1) {
        switch (c) {
        case 'd': o->device = optarg; break;
        case 's': o->seconds = positive(optarg); break;
        case 'a': o->algorithm = optarg; break;
        case 'f': o->hz = positive(optarg); break;
        case 'p': o->period_frames = (uint32_t)positive(optarg); break;
        case 'n': o->periods = (uint32_t)positive(optarg); break;
        default: return -1;
        }
    }
    return optind == argc && o->seconds > 0 && o->hz > 0 && o->period_frames > 0 && o->periods > 0 ? 0 : -1;
}

/* The device's chain: AudioLogic unless "none", then the volume. */
static int build_chain(struct chain *c, const char *algorithm) {
    struct soundd_stage s;
    if (strcmp(algorithm, "none") != 0 && (stage_audiologic_create(algorithm, &s) != 0 || chain_add(c, &s) != 0)) {
        fprintf(stderr, "soundd: no AudioLogic algorithm %s\n", algorithm);
        return -1;
    }
    return stage_gain_create(&s) == 0 ? chain_add(c, &s) : -1;
}

static void report(const struct options *o, const struct pcm *p, double took) {
    const struct engine_stats *s = &engine.stats;
    printf("soundd: %llu periods of %u frames in %.3f s (%s), %llu underruns, %llu interrupts, peak %.3f\n",
           (unsigned long long)s->played, o->period_frames, took, o->algorithm, (unsigned long long)s->underruns,
           (unsigned long long)p->interrupts, s->peak);
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* What the server runs with: its device, the device's chain, its source. */
struct server {
    struct pcm pcm;
    struct soundd_device device;
    struct chain chain;
    struct tone tone;
    struct soundd_source source;
};

static struct server server;

/* The device opened, its chain built and the tone wired in: 0, or -1 said. */
static int bring_up(const struct options *o, struct server *sv) {
    if (device_pcm_open(&sv->pcm, &sv->device, o->device, 48000, o->period_frames, o->periods) != 0) {
        fprintf(stderr, "soundd: %s: %s\n", o->device, strerror(errno));
        return -1;
    }
    source_tone_init(&sv->tone, &sv->source, o->hz, 48000, 0.25f);
    if (build_chain(&sv->chain, o->algorithm) != 0 || engine_init(&engine, &sv->device, &sv->chain) != 0 ||
        engine_add_source(&engine, &sv->source) != 0) {
        fprintf(stderr, "soundd: the device's chain did not come up\n");
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    struct options o;
    double from;
    if (parse(argc, argv, &o) != 0) {
        usage();
        return 2;
    }
    if (bring_up(&o, &server) != 0) {
        return 1;
    }
    from = seconds_now();
    if (engine_run(&engine, (uint64_t)(o.seconds * 48000.0 / o.period_frames)) != 0) {
        fprintf(stderr, "soundd: the device failed\n");
    }
    report(&o, &server.pcm, seconds_now() - from);
    chain_destroy(&server.chain);
    device_pcm_close(&server.pcm);
    return engine.stats.underruns == 0 ? 0 : 1;
}
