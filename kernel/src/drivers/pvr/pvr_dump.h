/* pvr_dump — what the core has and needs, by name, for the debugger (plan
 * C2.2). Pure. */
#ifndef MINIKERN_DRIVERS_PVR_DUMP_H
#define MINIKERN_DRIVERS_PVR_DUMP_H

#include <stdbool.h>
#include <stdint.h>

#include "pvr_device.h"

struct pvr_fact {
    const char *kind; /* "feature", "quirk" or "enhancement" */
    const char *name;
    bool here;
    bool counts; /* a feature that has a value */
    uint64_t value;
};

/* Fact n, from 0; false past the last. */
bool pvr_dump_fact(const struct pvr_device *core, uint32_t n, struct pvr_fact *out);

#endif
