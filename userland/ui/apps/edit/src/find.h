/* find — a text searched for a few words: the next place they stand, the
 * one before, how many there are, and the text with every one replaced.
 *
 * The search is Knuth, Morris and Pratt's: the query is prepared once (a
 * table of how far to fall back), and a text is then read once, whatever
 * the query and the text hold. Matches are counted and replaced from the
 * left and do not overlap. With match_case off, ASCII's letters match in
 * either case; everything else matches only itself. Pure. */
#ifndef RIO_EDIT_FIND_H
#define RIO_EDIT_FIND_H

#include <stdbool.h>
#include <stdint.h>

#define FIND_QUERY_MAX 256u /* a query's bytes at most */
#define FIND_NONE UINT32_MAX

struct find_query {
    char text[FIND_QUERY_MAX];
    uint16_t back[FIND_QUERY_MAX]; /* how many bytes still match after a mismatch at each */
    uint32_t n;                    /* 0: a query that finds nothing */
    bool match_case;
};

/* The query made of `n` bytes; one longer than FIND_QUERY_MAX finds nothing. */
void find_prepare(struct find_query *q, const char *text, uint32_t n, bool match_case);

/* Where the query first stands at or after `from`, or FIND_NONE. */
uint32_t find_next(const struct find_query *q, const char *text, uint32_t n, uint32_t from);

/* Where the last of the text's matches that begins before `before` stands, or FIND_NONE. */
uint32_t find_previous(const struct find_query *q, const char *text, uint32_t n, uint32_t before);

struct find_tally {
    uint32_t total;   /* matches in the text */
    uint32_t ordinal; /* which of them begins at the place asked about, from 1; 0 when none does */
};

struct find_tally find_count(const struct find_query *q, const char *text, uint32_t n, uint32_t at);

/* What replacing every match with `with` gives. Only the part that changes
 * is made: `from` up to `to` of the text is to be replaced by `bytes`
 * (`n` of them, the caller's to free). */
struct find_replaced {
    char *bytes;
    uint32_t n;
    uint32_t from, to;
    uint32_t count; /* matches replaced; 0: nothing to do, bytes is NULL */
    bool failed;    /* no memory, or the result would pass `most` bytes: nothing made */
};

/* `most`: the longest the whole text may be after. */
struct find_replaced find_replace_all(const struct find_query *q, const char *text, uint32_t n, const char *with, uint32_t with_n,
                                      uint32_t most);

#endif
