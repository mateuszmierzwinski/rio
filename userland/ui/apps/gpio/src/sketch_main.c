/* rio-sketch <file.lua> — a sketch (sketch.h) run on the header's pads
 * until it is told to end: SIGTERM or SIGINT stop it between two
 * instructions, and every pad it drove is an input again when it goes.
 * What it prints is a line on standard output, at once. Exit 0 when it was
 * stopped or had no loop(), 1 when it faulted (the fault on standard
 * error), 2 when it could not be started. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "riogpio.h"
#include "sketch.h"

#define SOURCE_ROOM 65536u

static volatile sig_atomic_t told_to_end;
static int pads = -1;

static void on_signal(int number) {
    (void)number;
    told_to_end = 1;
}

static int pad_mode(void *self, uint32_t pad, bool output) {
    (void)self;
    return output ? gpio_output(pads, pad, false) : gpio_input(pads, pad);
}

static int pad_write(void *self, uint32_t pad, bool high) {
    (void)self;
    return gpio_write(pads, pad, high);
}

static int pad_read(void *self, uint32_t pad) {
    (void)self;
    return gpio_read(pads, pad);
}

static void sleep_ms(void *self, uint32_t ms) {
    struct timespec t = {.tv_sec = ms / 1000u, .tv_nsec = (long)(ms % 1000u) * 1000000L};
    (void)self;
    (void)nanosleep(&t, NULL);
}

static uint64_t now_ms(void *self) {
    static struct timespec started;
    struct timespec now;
    (void)self;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    if (started.tv_sec == 0 && started.tv_nsec == 0) {
        started = now;
    }
    return (uint64_t)(now.tv_sec - started.tv_sec) * 1000u + (uint64_t)(now.tv_nsec / 1000000L) -
           (uint64_t)(started.tv_nsec / 1000000L);
}

static void say(void *self, const char *line) {
    (void)self;
    puts(line);
    fflush(stdout);
}

static bool stopped(void *self) {
    (void)self;
    return told_to_end != 0;
}

/* The file's text, NUL-ended; NULL when it cannot be read or is too long. */
static char *source_of(const char *path) {
    static char text[SOURCE_ROOM];
    FILE *f = fopen(path, "r");
    size_t n;
    if (f == NULL) {
        return NULL;
    }
    n = fread(text, 1, sizeof text, f);
    fclose(f);
    if (n == sizeof text) {
        return NULL;
    }
    text[n] = '\0';
    return text;
}

int main(int argc, char **argv) {
    static const struct sketch_port port = {pad_mode, pad_write, pad_read, sleep_ms, now_ms, say, stopped, NULL};
    char fault[SKETCH_FAULT];
    char *source = argc == 2 ? source_of(argv[1]) : NULL;
    enum sketch_end end;
    if (source == NULL) {
        fprintf(stderr, "usage: rio-sketch <file.lua> (a readable file under %u bytes)\n", SOURCE_ROOM);
        return 2;
    }
    pads = gpio_open();
    if (pads < 0) {
        fprintf(stderr, "rio-sketch: %s: %s\n", GPIO_DEVICE, strerror(-pads));
        return 2;
    }
    (void)signal(SIGTERM, on_signal);
    (void)signal(SIGINT, on_signal);
    (void)now_ms(NULL); /* the clock starts with the sketch */
    end = sketch_run(source, &port, 0, fault);
    gpio_close(pads);
    if (end == SKETCH_FAULTED) {
        fprintf(stderr, "%s\n", fault);
    }
    return end == SKETCH_FAULTED ? 1 : 0;
}
