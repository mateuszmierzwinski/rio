/* padset — which USB device is which pad (plan K10.13): the pad service's
 * table of the devices it has met. A device is asked what it is once; one
 * that is a pad has a place (0..PADS_MAX-1) until it is pulled out, one
 * that is not is remembered so it is not asked again. Pure. */
#ifndef RIO_PADSET_H
#define RIO_PADSET_H

#include <stdbool.h>
#include <stdint.h>

#define PADSET_DEVICES 32u /* the kernel's USB device numbers: 0..31 */
#define PADSET_PLACES 4u   /* pads at once: PADS_MAX */

enum padset_what { PADSET_UNKNOWN = 0, PADSET_PAD = 1, PADSET_NOT_A_PAD = 2 };

struct padset {
    uint8_t what[PADSET_DEVICES];
    uint8_t place[PADSET_DEVICES]; /* a pad's */
    bool taken[PADSET_PLACES];
};

/* What device `device` is known to be; a number past the table is no pad. */
enum padset_what padset_what(const struct padset *s, uint32_t device);

/* The device is a pad: its place, or -1 when every place is taken (it is
 * then remembered as no pad, until it is pulled out and comes again). */
int padset_add(struct padset *s, uint32_t device);

/* The device is no pad: not asked again. */
void padset_refuse(struct padset *s, uint32_t device);

/* A pad's place: -1 for a device that is not one. */
int padset_place(const struct padset *s, uint32_t device);

/* The device was pulled out: the place it had (free again), or -1. What
 * comes with that number next is asked anew. */
int padset_remove(struct padset *s, uint32_t device);

#endif
