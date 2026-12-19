/* pvr_fwtrace — the firmware's own log, read (plan C5.2, C9.2): a ring of
 * 32-bit words, each entry an id, a time in two words and up to 15 values;
 * the texts are in Imagination's pvr_rogue_fwif_sf.h. Pure.
 *
 * The firmware writes while this reads, so an entry may be half new: an id
 * that is none is passed over, and nothing in the ring is ever an address. */
#ifndef MINIKERN_DRIVERS_PVR_FWTRACE_H
#define MINIKERN_DRIVERS_PVR_FWTRACE_H

#include <stdbool.h>
#include <stdint.h>

#include "pvr_rogue_fwif.h"

#define PVR_FWTRACE_WORDS ROGUE_FW_TRACE_BUF_DEFAULT_SIZE_IN_DWORDS
#define PVR_FWTRACE_LINE 320u /* room for the longest line */

struct pvr_fwtrace {
    const volatile uint32_t *words;
    uint32_t start; /* where the firmware writes next: the oldest entry */
    uint32_t at;    /* words read from there */
};

/* Starts at the oldest entry; `pointer` is the firmware's. */
void pvr_fwtrace_open(struct pvr_fwtrace *t, const volatile void *words, uint32_t pointer);

/* The next entry as text with its newline, in the form of Linux's debugfs;
 * its length, 0 at the end. */
uint32_t pvr_fwtrace_next(struct pvr_fwtrace *t, char *out, uint32_t room);

/* Whether the firmware stopped itself, and where, as text with its newline. */
bool pvr_fwtrace_assert(const volatile struct rogue_fwif_tracebuf_space *s, char *out, uint32_t room);

#endif
