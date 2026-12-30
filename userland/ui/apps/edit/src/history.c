#include "history.h"

#include <stdlib.h>
#include <string.h>

/* The state the text is in: the last step done, or what lies under them all. */
static uint32_t state_now(const struct history *h) {
    return h->done != 0 ? h->step[h->done - 1u].serial : h->floor;
}

/* The steps from `from` on let go, with their bytes. */
static void forget_from(struct history *h, uint32_t from) {
    for (uint32_t i = from; i < h->count; i++) {
        h->bytes -= h->step[i].n;
        free(h->step[i].text);
    }
    h->count = from;
    h->done = h->done < from ? h->done : from;
}

/* Everything forgotten: the text as it is now is a state nothing leads back from. */
static void forget_all(struct history *h) {
    forget_from(h, 0);
    h->floor = ++h->serials;
    h->typing = false;
}

/* The oldest group forgotten: the state it led to is now the floor. */
static void forget_oldest_group(struct history *h) {
    uint32_t group = h->step[0].group, gone = 0;
    while (gone < h->count && h->step[gone].group == group) {
        h->bytes -= h->step[gone].n;
        free(h->step[gone].text);
        gone++;
    }
    h->floor = h->step[gone - 1u].serial;
    memmove(h->step, h->step + gone, (size_t)(h->count - gone) * sizeof *h->step);
    h->count -= gone, h->done -= gone;
}

static void keep_within_bounds(struct history *h) {
    while (h->count != 0 && (h->bytes > HISTORY_BYTES_MAX || h->count > HISTORY_STEPS_MAX)) {
        forget_oldest_group(h);
    }
}

/* Room for one more step; false with no memory. */
static bool room_for_a_step(struct history *h) {
    uint32_t wanted = h->room + 64u + h->room / 2u;
    struct history_step *grown;
    if (h->count < h->room) {
        return true;
    }
    grown = realloc(h->step, (size_t)wanted * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    h->step = grown, h->room = wanted;
    return true;
}

/* A step remembered after the ones done: what could be done again is let go
 * (the text went another way). Its bytes are `text`, which becomes the
 * history's. With no memory everything is forgotten. */
static void remember(struct history *h, bool inserted, uint32_t at, char *text, uint32_t n) {
    forget_from(h, h->done);
    if (text == NULL || !room_for_a_step(h)) {
        free(text);
        forget_all(h);
        return;
    }
    h->step[h->count++] = (struct history_step){.text = text, .at = at, .n = n, .group = h->group,
                                                 .serial = ++h->serials, .inserted = inserted};
    h->done = h->count;
    h->bytes += n;
    keep_within_bounds(h);
}

/* A copy of `n` bytes (one byte of room for none); NULL with no memory. */
static char *copy_of(const char *text, uint32_t n) {
    char *copy = malloc(n != 0 ? n : 1u);
    if (copy != NULL) {
        memcpy(copy, text, n);
    }
    return copy;
}

/* Whether typing `text` at `at` carries on the step before: that one was
 * typed and ended here, and this does not begin the blanks after a word. */
static bool joins(const struct history *h, uint32_t at, const char *text) {
    const struct history_step *last = h->done != 0 ? &h->step[h->done - 1u] : NULL;
    if (!h->typing || last == NULL || h->done != h->count || !last->inserted || last->at + last->n != at) {
        return false;
    }
    return last->n == 0 || text[0] != ' ' || last->text[last->n - 1u] == ' ';
}

/* The typed bytes added to the step before; false with no memory. */
static bool join(struct history *h, const char *text, uint32_t n) {
    struct history_step *last = &h->step[h->done - 1u];
    char *grown = realloc(last->text, (size_t)last->n + n);
    if (grown == NULL) {
        return false;
    }
    memcpy(grown + last->n, text, n);
    last->text = grown, last->n += n;
    last->serial = ++h->serials;
    h->bytes += n;
    return true;
}

void history_init(struct history *h) {
    *h = (struct history){0};
}

void history_free(struct history *h) {
    forget_from(h, 0);
    free(h->step);
    *h = (struct history){0};
}

void history_begin(struct history *h) {
    h->group++;
}

bool history_insert(struct history *h, struct buffer *b, uint32_t at, const char *text, uint32_t n, bool typed) {
    if (n == 0 || !buffer_insert(b, at, text, n)) {
        return n == 0;
    }
    if (!typed || !joins(h, at, text) || !join(h, text, n)) {
        remember(h, true, at, copy_of(text, n), n);
    }
    h->typing = typed && h->count != 0;
    return true;
}

void history_delete(struct history *h, struct buffer *b, uint32_t at, uint32_t n) {
    char *taken;
    at = at < b->length ? at : b->length;
    n = n < b->length - at ? n : b->length - at;
    if (n == 0) {
        return;
    }
    taken = malloc(n);
    if (taken != NULL) {
        (void)buffer_copy(b, at, n, taken);
    }
    buffer_delete(b, at, n);
    remember(h, false, at, taken, n);
    h->typing = false;
}

/* One step's change made to the buffer, forwards or backwards; where it ended. False when the buffer refused. */
static bool apply(struct buffer *b, const struct history_step *s, bool forwards, uint32_t *caret) {
    if (s->inserted == forwards) {
        *caret = s->at + s->n;
        return buffer_insert(b, s->at, s->text, s->n);
    }
    buffer_delete(b, s->at, s->n);
    *caret = s->at;
    return true;
}

bool history_undo(struct history *h, struct buffer *b, uint32_t *caret) {
    uint32_t group = h->done != 0 ? h->step[h->done - 1u].group : 0;
    bool any = h->done != 0;
    h->typing = false;
    while (h->done != 0 && h->step[h->done - 1u].group == group) {
        if (!apply(b, &h->step[h->done - 1u], false, caret)) {
            forget_all(h);
            return true;
        }
        h->done--;
    }
    return any;
}

bool history_redo(struct history *h, struct buffer *b, uint32_t *caret) {
    uint32_t group = h->done < h->count ? h->step[h->done].group : 0;
    bool any = h->done < h->count;
    h->typing = false;
    while (h->done < h->count && h->step[h->done].group == group) {
        if (!apply(b, &h->step[h->done], true, caret)) {
            forget_all(h);
            return true;
        }
        h->done++;
    }
    return any;
}

void history_saved(struct history *h) {
    h->saved = state_now(h);
    h->typing = false;
}

bool history_modified(const struct history *h) {
    return state_now(h) != h->saved;
}
