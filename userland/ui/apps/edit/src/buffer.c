#include "buffer.h"

#include <stdlib.h>
#include <string.h>

#define SLACK 4096u /* bytes of gap a grown block starts with */

/* Where the text's byte `at` lies in the block. */
static uint32_t place(const struct buffer *b, uint32_t at) {
    return at < b->gap_at ? at : at + (b->room - b->length);
}

/* The gap moved to `at`: the bytes between its old place and the new cross it. */
static void move_gap(struct buffer *b, uint32_t at) {
    uint32_t gap = b->room - b->length;
    if (at < b->gap_at) {
        memmove(b->text + at + gap, b->text + at, b->gap_at - at);
    } else if (at > b->gap_at) {
        memmove(b->text + b->gap_at, b->text + b->gap_at + gap, at - b->gap_at);
    }
    b->gap_at = at;
}

/* Room for `more` bytes in the gap; false with no memory, nothing changed. */
static bool grow_text(struct buffer *b, uint32_t more) {
    uint32_t wanted = b->length + more + SLACK + b->length / 4u;
    char *grown;
    if (b->room - b->length >= more) {
        return true;
    }
    move_gap(b, b->length);
    grown = realloc(b->text, wanted);
    if (grown == NULL) {
        return false;
    }
    b->text = grown, b->room = wanted;
    return true;
}

/* Room for `more` lines in the index; false with no memory, nothing changed. */
static bool grow_lines(struct buffer *b, uint32_t more) {
    uint32_t wanted = b->lines + more + 64u + b->lines / 4u;
    struct buffer_line *grown;
    if (b->line_room - b->lines >= more) {
        return true;
    }
    grown = realloc(b->line, (size_t)wanted * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    b->line = grown, b->line_room = wanted;
    return true;
}

static uint32_t count_lf(const char *text, uint32_t n) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < n; i++) {
        count += text[i] == '\n' ? 1u : 0u;
    }
    return count;
}

/* The changed lines widened by a change at line `first` that took `removed`
 * lines after it away and put `added` in: what was counted changed before
 * moves with its lines. */
static void mark_changed(struct buffer *b, uint32_t first, uint32_t removed, uint32_t added) {
    uint32_t from = b->dirty_from, to = b->dirty_to;
    if (from == to) {
        from = first, to = first;
    }
    if (from > first + removed) {
        from = from + added - removed;
    }
    to = to > first + removed ? to + added - removed : first + added + 1u;
    b->dirty_from = from < first ? from : first;
    b->dirty_to = to > first + added + 1u ? to : first + added + 1u;
    b->revision++;
}

/* The index after `n` bytes with `added` line ends went in at `at`, in line
 * `first`: the lines after move up and on, the new ones start after each LF. */
static void index_inserted(struct buffer *b, uint32_t first, uint32_t at, const char *text, uint32_t n, uint32_t added) {
    uint32_t next = first + 1u;
    memmove(b->line + next + added, b->line + next, (size_t)(b->lines - next) * sizeof *b->line);
    b->lines += added;
    for (uint32_t i = next + added; i < b->lines; i++) {
        b->line[i].start += n;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (text[i] == '\n') {
            b->line[next++] = (struct buffer_line){.start = at + i + 1u};
        }
    }
    b->line[first].laid = 0;
}

bool buffer_init(struct buffer *b, const char *text, uint32_t n) {
    *b = (struct buffer){0};
    if (!grow_text(b, 1) || !grow_lines(b, 1)) {
        buffer_free(b);
        return false;
    }
    b->line[0] = (struct buffer_line){0};
    b->lines = 1;
    if (n != 0 && !buffer_insert(b, 0, text, n)) {
        buffer_free(b);
        return false;
    }
    buffer_dirty_all(b);
    return true;
}

void buffer_free(struct buffer *b) {
    free(b->text);
    free(b->line);
    *b = (struct buffer){0};
}

bool buffer_insert(struct buffer *b, uint32_t at, const char *text, uint32_t n) {
    uint32_t added = count_lf(text, n), first;
    at = at < b->length ? at : b->length;
    if (n > BUFFER_BYTES_MAX - b->length || !grow_text(b, n) || !grow_lines(b, added)) {
        return false;
    }
    first = buffer_line_of(b, at);
    move_gap(b, at);
    memcpy(b->text + at, text, n);
    b->gap_at += n, b->length += n;
    index_inserted(b, first, at, text, n, added);
    mark_changed(b, first, 0, added);
    return true;
}

void buffer_delete(struct buffer *b, uint32_t at, uint32_t n) {
    uint32_t first, last;
    at = at < b->length ? at : b->length;
    n = n < b->length - at ? n : b->length - at;
    first = buffer_line_of(b, at), last = buffer_line_of(b, at + n);
    move_gap(b, at);
    b->length -= n;
    memmove(b->line + first + 1u, b->line + last + 1u, (size_t)(b->lines - last - 1u) * sizeof *b->line);
    b->lines -= last - first;
    for (uint32_t i = first + 1u; i < b->lines; i++) {
        b->line[i].start -= n;
    }
    b->line[first].laid = 0;
    mark_changed(b, first, last - first, 0);
}

char buffer_byte(const struct buffer *b, uint32_t at) {
    return at < b->length ? b->text[place(b, at)] : '\0';
}

uint32_t buffer_copy(const struct buffer *b, uint32_t at, uint32_t n, char *out) {
    uint32_t before;
    at = at < b->length ? at : b->length;
    n = n < b->length - at ? n : b->length - at;
    before = at < b->gap_at ? (n < b->gap_at - at ? n : b->gap_at - at) : 0;
    memcpy(out, b->text + at, before);
    memcpy(out + before, b->text + place(b, at + before), n - before);
    return n;
}

const char *buffer_span(struct buffer *b, uint32_t at, uint32_t *n) {
    at = at < b->length ? at : b->length;
    *n = *n < b->length - at ? *n : b->length - at;
    if (b->gap_at > at && b->gap_at < at + *n) {
        move_gap(b, b->gap_at - at < at + *n - b->gap_at ? at : at + *n);
    }
    return b->text + (at < b->gap_at ? at : at + (b->room - b->length));
}

uint32_t buffer_line_of(const struct buffer *b, uint32_t at) {
    uint32_t low = 0, high = b->lines;
    while (high - low > 1u) {
        uint32_t middle = low + (high - low) / 2u;
        if (b->line[middle].start <= at) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

uint32_t buffer_line_start(const struct buffer *b, uint32_t line) {
    return b->line[line < b->lines ? line : b->lines - 1u].start;
}

uint32_t buffer_line_end(const struct buffer *b, uint32_t line) {
    return line + 1u < b->lines ? b->line[line + 1u].start - 1u : b->length;
}

void buffer_dirty_all(struct buffer *b) {
    b->dirty_from = 0, b->dirty_to = b->lines;
    b->revision++;
}

void buffer_clean(struct buffer *b) {
    b->dirty_from = 0, b->dirty_to = 0;
}
