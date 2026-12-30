/* words: the tutor's list of ordinary English words, all in small letters,
 * and which of them a learner can type with the keys taught so far. Pure. */
#ifndef RIO_TYPING_WORDS_H
#define RIO_TYPING_WORDS_H

#include <stdint.h>

#include "keyset.h"

#define WORDS_MOST 640u   /* room for every word's number */
#define WORDS_LENGTH_MAX 12u

uint32_t words_count(void);

/* Word `index` of the list; "" past its end. */
const char *words_at(uint32_t index);

/* The numbers of the words whose every letter is in `keys`, into `out`
 * (room for `room` of them), in the list's order; how many. */
uint32_t words_filter(const struct keyset *keys, uint16_t *out, uint32_t room);

#endif
