#include "find.h"

#include <stdlib.h>
#include <string.h>

/* The byte as it is compared: an ASCII capital as its small letter unless the case counts. */
static char folded(const struct find_query *q, char c) {
    return !q->match_case && c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

void find_prepare(struct find_query *q, const char *text, uint32_t n, bool match_case) {
    uint32_t matched = 0;
    *q = (struct find_query){.n = n <= FIND_QUERY_MAX ? n : 0, .match_case = match_case};
    for (uint32_t i = 0; i < q->n; i++) {
        q->text[i] = folded(q, text[i]);
    }
    for (uint32_t i = 1; i < q->n; i++) {
        while (matched > 0 && q->text[i] != q->text[matched]) {
            matched = q->back[matched - 1u];
        }
        matched += q->text[i] == q->text[matched] ? 1u : 0u;
        q->back[i] = (uint16_t)matched;
    }
}

uint32_t find_next(const struct find_query *q, const char *text, uint32_t n, uint32_t from) {
    uint32_t matched = 0;
    for (uint32_t i = from; q->n != 0 && i < n; i++) {
        char c = folded(q, text[i]);
        while (matched > 0 && c != q->text[matched]) {
            matched = q->back[matched - 1u];
        }
        matched += c == q->text[matched] ? 1u : 0u;
        if (matched == q->n) {
            return i + 1u - q->n;
        }
    }
    return FIND_NONE;
}

uint32_t find_previous(const struct find_query *q, const char *text, uint32_t n, uint32_t before) {
    uint32_t last = FIND_NONE;
    for (uint32_t at = find_next(q, text, n, 0); at != FIND_NONE && at < before; at = find_next(q, text, n, at + q->n)) {
        last = at;
    }
    return last;
}

struct find_tally find_count(const struct find_query *q, const char *text, uint32_t n, uint32_t at) {
    struct find_tally tally = {0};
    for (uint32_t found = find_next(q, text, n, 0); found != FIND_NONE; found = find_next(q, text, n, found + q->n)) {
        tally.total++;
        tally.ordinal = found == at ? tally.total : tally.ordinal;
    }
    return tally;
}

/* The matches' count and the first one's start and the last one's end, into `r`. */
static void measure_matches(const struct find_query *q, const char *text, uint32_t n, struct find_replaced *r) {
    for (uint32_t at = find_next(q, text, n, 0); at != FIND_NONE; at = find_next(q, text, n, at + q->n)) {
        r->from = r->count == 0 ? at : r->from;
        r->to = at + q->n;
        r->count++;
    }
}

/* The text from the first match to the last with each match written as `with`, into `out`. */
static void write_replaced(const struct find_query *q, const char *text, const struct find_replaced *r, const char *with, uint32_t with_n,
                           char *out) {
    uint32_t copied = r->from;
    for (uint32_t at = r->from; at != FIND_NONE && at < r->to; at = find_next(q, text, r->to, at + q->n)) {
        memcpy(out, text + copied, at - copied);
        out += at - copied;
        memcpy(out, with, with_n);
        out += with_n;
        copied = at + q->n;
    }
}

struct find_replaced find_replace_all(const struct find_query *q, const char *text, uint32_t n, const char *with, uint32_t with_n,
                                      uint32_t most) {
    struct find_replaced r = {0};
    uint64_t after, middle;
    measure_matches(q, text, n, &r);
    if (r.count == 0) {
        return r;
    }
    middle = (uint64_t)(r.to - r.from) - (uint64_t)r.count * q->n + (uint64_t)r.count * with_n;
    after = (uint64_t)n - (r.to - r.from) + middle;
    r.bytes = after <= most ? malloc(middle != 0 ? (size_t)middle : 1u) : NULL;
    if (r.bytes == NULL) {
        return (struct find_replaced){.failed = true};
    }
    r.n = (uint32_t)middle;
    write_replaced(q, text, &r, with, with_n, r.bytes);
    return r;
}
