/* suggest: "did you mean ...?" for a word Logo does not know. The edit
 * distance between two short words (a letter changed, dropped, added or two
 * neighbours swapped each count one), and the nearest of a list of known
 * words when it is near enough to be a slip of the fingers. Pure. */
#ifndef RIO_LOGO_SUGGEST_H
#define RIO_LOGO_SUGGEST_H

#include <stddef.h>
#include <stdint.h>

#define SUGGEST_WORD_MAX 32u /* longer words are never near anything */
#define SUGGEST_FAR 99u

/* How many slips turn `a` into `b`, without regard to case; SUGGEST_FAR when either is longer than SUGGEST_WORD_MAX. */
uint32_t suggest_distance(const char *a, size_t an, const char *b, size_t bn);

/* How many slips a word of `n` letters may have and still be taken for another: 0 for one letter, 1 up to five, 2 beyond. */
uint32_t suggest_allowance(size_t n);

/* Carries the best match from one list of known words to the next. */
struct suggest_best {
    const char *word; /* NULL: nothing near yet */
    uint32_t distance;
};

/* `known` weighed against the best so far for the word typed (`n` bytes): kept when it is nearer and near enough. */
void suggest_weigh(struct suggest_best *best, const char *typed, size_t n, const char *known);

#endif
