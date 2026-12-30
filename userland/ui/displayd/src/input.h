/* input — displayd's end of the input ring (plan E4.4): attached to
 * core.servers.display.input when the policy names displayd, drained each
 * frame into the window manager and the focused window. */
#ifndef DISPLAYD_INPUT_H
#define DISPLAYD_INPUT_H

#include <stdbool.h>
#include <stddef.h>

#include "input_ring.h"

struct input {
    int fd;
    struct input_area *area;
    size_t bytes;
};

/* What draining does with each event: the caller's. */
struct input_handler {
    void (*pointer)(void *ctx, int32_t x, int32_t y, uint32_t buttons);
    void (*key)(void *ctx, uint32_t keysym, bool down);
    void *ctx;
    /* The pointer moved by (dx, dy) with these buttons and the wheel turned
     * `wheel` notches; NULL: such events are passed over. */
    void (*motion)(void *ctx, int32_t dx, int32_t dy, uint32_t buttons, int32_t wheel);
};

/* Attaches and readies the ring; false (and no input) when the area is not
 * there or displayd is not its member. */
bool input_attach(struct input *in);

/* Hands every event written since the last call to h; how many. Bounded by the
 * ring: a writer that got further ahead loses its oldest events, not displayd
 * its frame. */
uint32_t input_drain(struct input *in, const struct input_handler *h);

void input_detach(struct input *in);

#endif
