/* client_areas — the window protocol's named areas mapped for displayd (plan
 * E4.6): the control area and each connection's surface area, the header set
 * and every connection free. The system's side: clients.c stays pure. */
#ifndef DISPLAYD_CLIENT_AREAS_H
#define DISPLAYD_CLIENT_AREAS_H

#include <stdbool.h>
#include <stdint.h>

#include "window_proto.h"

struct client_areas {
    struct window_control *control;
    uint32_t *surface[WINDOW_SLOTS]; /* as pixels: offsets into them are 4-aligned */
    int surface_fd[WINDOW_SLOTS];    /* kept open for `client_areas_fresh`; -1: none */
};

/* Bytes of surface `slot` that the GPU drew, dropped from the caches so that
 * reading them reads what it drew (the kernel's NAMEDAREA_IOC_FRESH). */
void client_areas_fresh(const struct client_areas *a, uint32_t slot, uint32_t offset, uint32_t bytes);

/* Maps them; false (and no programs' windows) when the control area is not
 * there or displayd is not its member. A surface area that is missing leaves
 * its connection unable to show a window, and the others as they are. */
bool client_areas_map(struct client_areas *a);

/* Says the server is gone. */
void client_areas_unmap(struct client_areas *a);

#endif
