/* sketch — a person's Lua program run as an Arduino sketch is (plan
 * E5.24): `init()` once, then `loop()` again and again until it is stopped.
 * What the program may call:
 *
 *   pinMode(pad, OUTPUT)    pinMode(pad, INPUT)
 *   digitalWrite(pad, HIGH) digitalWrite(pad, LOW)
 *   digitalRead(pad)        HIGH or LOW
 *   delay(ms)   millis()    print(...)
 *
 * and Lua's own `string`, `table` and `math`. A pad is its JH7110 number
 * ("GPIO44" is 44). There is no file, no program and no network to reach
 * from here: `io`, `os`, `package`, `debug`, `load`, `dofile` and `require`
 * are not given. A loop that never returns is still stopped: the
 * interpreter is asked every few hundred instructions.
 *
 * The pads, the clock and the words printed go through a port, so the
 * whole of this runs on a build machine with pretended pads. */
#ifndef RIO_GPIO_SKETCH_H
#define RIO_GPIO_SKETCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SKETCH_FAULT 200u

struct sketch_port {
    int (*mode)(void *self, uint32_t pad, bool output); /* 0, or a negative errno */
    int (*write)(void *self, uint32_t pad, bool high);
    int (*read)(void *self, uint32_t pad); /* 0, 1, or a negative errno */
    void (*sleep_ms)(void *self, uint32_t ms);
    uint64_t (*now_ms)(void *self);
    void (*say)(void *self, const char *line); /* one line a `print` made, without its end */
    bool (*stopped)(void *self);               /* asked often: true ends the run */
    void *self;
};

enum sketch_end {
    SKETCH_STOPPED,   /* the port said stop, or `loops` were made */
    SKETCH_NO_LOOP,   /* the program has no loop(): init() ran and that was all */
    SKETCH_FAULTED,   /* it could not be read, or it failed: `fault` says where and why */
};

/* Runs `source`. `loops` 0: until stopped; otherwise that many turns of
 * loop() (for tests). `fault` (room SKETCH_FAULT) is "" unless it faulted. */
enum sketch_end sketch_run(const char *source, const struct sketch_port *port, uint32_t loops, char *fault);

/* What a refusal of a pad means, for the person: "GPIO19 is not a pin of the header". */
void sketch_pad_fault(uint32_t pad, int error, char *out, size_t room);

#endif
