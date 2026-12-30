/* weak: which keys a learner is weak at, from how often each was struck
 * right and wrong, and a choice among keys that favours the weak ones.
 * Tables have KEYSET_CODES places, one a character. Pure. */
#ifndef RIO_TYPING_WEAK_H
#define RIO_TYPING_WEAK_H

#include <stdint.h>

#include "keyset.h"

#define WEAK_WEIGHT_NEW 3u   /* a key struck too seldom to judge: worth meeting */
#define WEAK_WEIGHT_MOST 10u
#define WEAK_JUDGED_FROM 5u  /* strikes from which a key's share of misses counts */

/* A weight for every key of `keys` into `weight`: 1 for a key never
 * missed, more the larger its share of misses, WEAK_WEIGHT_NEW for one
 * struck fewer than WEAK_JUDGED_FROM times, 0 for a key not in the set. */
void weak_weights(const uint32_t *hits, const uint32_t *misses, const struct keyset *keys, uint32_t *weight);

/* One character of `among`, each as likely as its weight says (all alike
 * when `weight` is NULL or all are 0); `roll` is any number, the chance.
 * 0 for an empty text. */
char weak_pick(const uint32_t *weight, const char *among, uint32_t roll);

/* The keys missed most by count, the most missed first (of two alike the
 * lower character), into `out` with its end: at most `most` of them, only
 * keys missed at all. How many. */
uint32_t weak_most_missed(const uint32_t *missed, char *out, uint32_t most);

#endif
