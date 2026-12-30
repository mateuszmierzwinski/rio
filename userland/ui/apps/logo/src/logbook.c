#include "logbook.h"

#include <string.h>

/* One line kept, cut to the room without cutting a character in two. */
static void add_line(struct logbook *l, enum logbook_kind kind, const char *text, size_t n) {
    struct logbook_line *line = &l->line[l->next];
    n = n >= LOGBOOK_BYTES ? LOGBOOK_BYTES - 1u : n;
    while (n > 0 && ((uint8_t)text[n] & 0xc0u) == 0x80u) {
        n--;
    }
    memcpy(line->text, text, n);
    line->text[n] = '\0';
    line->kind = (uint8_t)kind;
    l->next = (l->next + 1u) % LOGBOOK_LINES;
    l->count += l->count < LOGBOOK_LINES ? 1u : 0u;
    l->added++;
}

void logbook_add(struct logbook *l, enum logbook_kind kind, const char *text) {
    while (*text != '\0') {
        size_t n = strcspn(text, "\n");
        add_line(l, kind, text, n);
        text += n;
        text += *text == '\n' ? 1 : 0;
    }
}

const struct logbook_line *logbook_recent(const struct logbook *l, uint32_t back) {
    if (back >= l->count) {
        return NULL;
    }
    return &l->line[(l->next + LOGBOOK_LINES - 1u - back) % LOGBOOK_LINES];
}

void logbook_clear(struct logbook *l) {
    l->count = l->next = 0;
    l->added++;
}
