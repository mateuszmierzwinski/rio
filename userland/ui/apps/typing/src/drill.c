#include "drill.h"

#include <string.h>

void drill_begin(struct drill *d, const char *text) {
    memset(d, 0, sizeof *d);
    while (text != NULL && d->length + 1u < DRILL_TEXT_MAX && keyset_is_key(text[d->length])) {
        d->text[d->length] = text[d->length];
        d->length++;
    }
}

char drill_wanted(const struct drill *d) {
    return d->at < d->length ? d->text[d->at] : 0;
}

bool drill_is_done(const struct drill *d) {
    return d->at >= d->length;
}

static void count(uint32_t *counter) {
    if (*counter < DRILL_COUNT_MOST) {
        (*counter)++;
    }
}

/* The time since the last key, never negative and never more than a long wait counts. */
static int64_t gap(const struct drill *d, int64_t now_ms) {
    int64_t since = now_ms - d->last_ms;
    if (!d->running || since < 0) {
        return 0;
    }
    return since > DRILL_GAP_MOST_MS ? DRILL_GAP_MOST_MS : since;
}

/* The clock moved on to this key: the first key of a drill starts it. */
static void keep_time(struct drill *d, struct tally *t, int64_t now_ms) {
    t->ms += gap(d, now_ms);
    d->running = true;
    d->last_ms = now_ms;
}

enum drill_step drill_type(struct drill *d, struct tally *t, char ch, int64_t now_ms) {
    char wanted = drill_wanted(d);
    if (wanted == 0 || !keyset_is_key(ch)) {
        return DRILL_IGNORED;
    }
    keep_time(d, t, now_ms);
    if (ch != wanted) {
        d->slipped[d->at] = 1;
        count(&t->misses);
        count(&t->missed[(uint32_t)wanted]);
        return DRILL_WRONG;
    }
    count(&t->hits);
    count(&t->struck[(uint32_t)wanted]);
    d->at++;
    if (drill_is_done(d)) {
        d->running = false;
        return DRILL_FINISHED;
    }
    return DRILL_RIGHT;
}

void drill_resume(struct drill *d, int64_t now_ms) {
    d->last_ms = now_ms;
}

int64_t drill_live_ms(const struct drill *d, const struct tally *t, int64_t now_ms) {
    return t->ms + gap(d, now_ms);
}
