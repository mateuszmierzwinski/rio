/* soundd — RIO's sound server (plan E3.2). For now it drives one device with
 * its own test tone through the device's chain, which is what the E3.2 soak
 * measures; programs' streams join when named shared areas exist (X1.4).
 *
 *   soundd [-d /dev/pcm0] [-s seconds | -D] [-a algorithm|none] [-f hz] [-p frames] [-n periods] [-x]
 *
 * As the board's service it is `soundd -x -D`: programs' streams, until stopped. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "device_pcm.h"
#include "device_tap.h"
#include "usbout.h"
#include "engine.h"
#include "resample.h"
#include "source_tone.h"
#include "stage_audiologic.h"
#include "stage_gain.h"
#include "streams_attach.h"

struct options {
    const char *device, *algorithm;
    const char *usb_ids; /* -u: a USB sound device by its ids, wherever it is numbered now; NULL: none asked for */
    const char *record; /* -w: what is played, also into this WAV file; NULL: not */
    double seconds, hz;
    uint32_t period_frames, periods;
    bool streams; /* programs' streams (-x), and no tone */
    bool forever; /* -D: until stopped, whatever -s says */
};

static struct engine engine; /* 128 KiB of buffers: not on the stack */

static void usage(void) {
    fprintf(stderr, "usage: soundd [-d device | -u vendor:product] [-s seconds | -D] [-a algorithm|none] [-f hz] [-p period frames] [-n periods] [-x] [-w file.wav]\n"
                    "  RIO's sound server: programs' streams (-x, from " STREAMS_DEVICE "), or a test tone,\n"
                    "  through the device's chain. -D: a daemon, until it is stopped (the service).\n"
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
    *o = (struct options){.device = "/dev/pcm0", .algorithm = "none", /* no effect unless one is chosen (Matt, 2026-12-29) */ .seconds = 10.0, .hz = 440.0,
                          .period_frames = 480u, .periods = 4u};
    while ((c = getopt(argc, argv, "d:u:s:a:f:p:n:xw:Dh")) != -1) {
        switch (c) {
        case 'd': o->device = optarg; break;
        case 'u': o->usb_ids = optarg; break;
        case 's': o->seconds = positive(optarg); break;
        case 'a': o->algorithm = optarg; break;
        case 'f': o->hz = positive(optarg); break;
        case 'p': o->period_frames = (uint32_t)positive(optarg); break;
        case 'n': o->periods = (uint32_t)positive(optarg); break;
        case 'x': o->streams = true; break;
        case 'D': o->forever = true; break;
        case 'w': o->record = optarg; break;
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
    printf("soundd: slowest fill %.2f ms, longest wait %.2f ms; underruns at", s->worst_fill * 1e3,
           s->worst_wait * 1e3);
    for (uint64_t i = 0; i < s->underruns && i < ENGINE_UNDERRUNS_KEPT; i++) {
        printf(" %.2f s", s->underrun_at[i]);
    }
    printf("\n");
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The filters for the rates programs commonly play at, designed before the
 * device starts: a design in a period cost underruns (resample.h). */
static void prepare_common_rates(void) {
    static const uint32_t rates[] = {44100u, 32000u, 22050u, 24000u, 16000u};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        (void)resampler_prepare(rates[i], 48000u);
    }
}

/* What the server runs with: its device, the device's chain, its source. */
struct server {
    struct pcm pcm;
    struct soundd_device device;
    struct device_tap tap; /* -w */
    struct chain chain;
    struct tone tone;
    struct soundd_source source;
    struct streams_server streams;
};

static struct server server;

/* A mixer asked for another 3D effect: a chain with it is built and
 * configured beside the one playing, and takes its place between two
 * periods; one that does not come up leaves the device as it was. */
static void change_effect(void *ctx, const char *algorithm) {
    struct server *sv = ctx;
    struct chain fresh = {0}, old;
    if (build_chain(&fresh, algorithm) != 0 || chain_configure(&fresh, sv->chain.rate, sv->chain.channels) != 0) {
        chain_destroy(&fresh);
        return;
    }
    old = sv->chain;
    sv->chain = fresh;
    chain_destroy(&old);
}

#define THE_JACK "/dev/pcm0"

/* The device asked for, or the board's jack when that one will not open: a
 * USB sound device that was unplugged must not leave the computer silent
 * for want of the service (it is chosen again by plugging it in and
 * restarting the server). 0, or -1 said. */
/* The device a USB sound device asked for by its ids (-u) is now, from the
 * kernel's list; `asked` when none was asked for or it is not plugged in. */
static const char *device_now(const struct options *o, const char *asked) {
    static char list[4096], device[USBOUT_DEVICE];
    FILE *f = o->usb_ids != NULL ? fopen(USBOUT_LIST, "r") : NULL;
    size_t n = f != NULL ? fread(list, 1, sizeof list - 1u, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    list[n] = '\0';
    if (f != NULL && usbout_device_of(list, o->usb_ids, device)) {
        return device;
    }
    if (o->usb_ids != NULL) {
        fprintf(stderr, "soundd: no USB sound device %s is plugged in\n", o->usb_ids);
    }
    return asked;
}

static int open_the_output(const struct options *o_asked, struct server *sv) {
    struct options now = *o_asked;
    const struct options *o = &now;
    now.device = device_now(o_asked, o_asked->usb_ids != NULL ? THE_JACK : o_asked->device);
    if (device_pcm_open(&sv->pcm, &sv->device, o->device, 48000, o->period_frames, o->periods) == 0) {
        return 0;
    }
    fprintf(stderr, "soundd: %s: %s\n", o->device, strerror(errno));
    if (strcmp(o->device, THE_JACK) == 0) {
        return -1;
    }
    fprintf(stderr, "soundd: playing through %s instead\n", THE_JACK);
    if (device_pcm_open(&sv->pcm, &sv->device, THE_JACK, 48000, o->period_frames, o->periods) == 0) {
        return 0;
    }
    fprintf(stderr, "soundd: %s: %s\n", THE_JACK, strerror(errno));
    return -1;
}

/* The device opened, its chain built and the tone wired in: 0, or -1 said. */
static int bring_up(const struct options *o, struct server *sv) {
    if (open_the_output(o, sv) != 0) {
        return -1;
    }
    if (o->record != NULL && device_tap_open(&sv->tap, &sv->device, o->record) != 0) {
        fprintf(stderr, "soundd: %s: %s\n", o->record, strerror(errno));
        return -1;
    }
    source_tone_init(&sv->tone, &sv->source, o->hz, 48000, 0.25f);
    if (build_chain(&sv->chain, o->algorithm) != 0 ||
        engine_init(&engine, o->record != NULL ? &sv->tap.outer : &sv->device, &sv->chain) != 0 ||
        (!o->streams && engine_add_source(&engine, &sv->source) != 0)) {
        fprintf(stderr, "soundd: the device's chain did not come up\n");
        return -1;
    }
    if (o->streams) {
        prepare_common_rates();
    }
    if (o->streams && streams_serve(&sv->streams, &engine, 48000, o->period_frames) != 0) {
        fprintf(stderr, "soundd: %s: %s\n", STREAMS_DEVICE, strerror(errno));
        return -1;
    }
    if (o->streams) {
        sv->streams.effect = change_effect, sv->streams.effect_ctx = sv;
        streams_say_effect(&sv->streams, o->algorithm);
    }
    return 0;
}

#ifndef SCHED_RESET_ON_FORK
#define SCHED_RESET_ON_FORK 0x40000000
#endif

/* The thread that feeds the device runs ahead of every program and of the
 * desktop's drawing (round-robin at 30; displayd is 20, the input thread 40):
 * a period is 10 ms, and sound that waits for a turn among busy programs
 * is heard as a gap, where a late picture is not seen (Matt 2026-12-26: as
 * BeOS did, not as Linux does). It works a fraction of each period and
 * sleeps for the device. Asked of the kernel directly: musl's
 * sched_setscheduler answers ENOSYS without asking. Refused (not root, a
 * test on Linux), it runs as it did. */
static void mix_ahead_of_programs(void) {
    int priority = 30;
    (void)syscall(SYS_sched_setscheduler, 0, 2 /* SCHED_RR */ | SCHED_RESET_ON_FORK, &priority);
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
    engine.clock = seconds_now;
    mix_ahead_of_programs();
    from = seconds_now();
    if (engine_run(&engine, o.forever ? 0u : (uint64_t)(o.seconds * 48000.0 / o.period_frames)) != 0) {
        fprintf(stderr, "soundd: the device failed\n");
    }
    report(&o, &server.pcm, seconds_now() - from);
    if (o.streams) {
        streams_stop(&server.streams);
    }
    if (o.record != NULL) {
        device_tap_close(&server.tap);
        printf("soundd: %llu frames recorded into %s\n", (unsigned long long)server.tap.frames, o.record);
    }
    chain_destroy(&server.chain);
    device_pcm_close(&server.pcm);
    return engine.stats.underruns == 0 ? 0 : 1;
}
