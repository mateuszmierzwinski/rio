/* compose: a text to type, made from the word list and the keys a learner
 * knows: real words where enough of them can be typed, made-up syllables
 * where not, with capitals, sentence marks, digits and signs mixed in once
 * those are taught. Weights lean the choice towards weak keys. The text
 * never asks for a key outside the set. Pure: the same request gives the
 * same text. */
#ifndef RIO_TYPING_COMPOSE_H
#define RIO_TYPING_COMPOSE_H

#include <stddef.h>
#include <stdint.h>

#include "keyset.h"

#define COMPOSE_WORDS_FEW 6u /* with fewer words to choose from, syllables are made up */
#define COMPOSE_TOKEN_MAX 16u

struct compose_request {
    struct keyset keys;     /* the keys the text may ask for; the space is always one */
    const uint32_t *weight; /* a weight a key (KEYSET_CODES of them), or NULL: all alike */
    uint32_t seed;
    size_t length;          /* how long the text may be, in characters */
};

/* The text into `out` with its end: words a space apart, no space first
 * or last, at most `length` characters and fewer than `room`. Its length;
 * 0 when nothing fits or the set holds no key but the space. */
size_t compose_text(const struct compose_request *request, char *out, size_t room);

#endif
