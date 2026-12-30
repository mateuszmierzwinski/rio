#include "tail.h"

#include <stdio.h>
#include <string.h>

void tail_init(struct tail *t, char mark) {
    memset(t, 0, sizeof *t);
    t->mark = mark;
}

static bool is_progress(const struct tail *t) {
    return t->mark != 0 && t->have >= 2 && t->now[0] == t->mark && t->now[1] == ' ';
}

/* The line being read is whole: counted when it is progress, else kept over the oldest. */
static void finish_line(struct tail *t) {
    if (is_progress(t)) {
        t->counted++;
    } else if (t->have != 0) {
        t->now[t->have] = '\0';
        memcpy(t->line[t->kept % TAIL_LINES], t->now, t->have + 1u);
        t->kept++;
    }
    t->have = 0;
}

void tail_feed(struct tail *t, const char *bytes, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)bytes[i];
        if (c == '\n') {
            finish_line(t);
        } else if (t->have + 1u < TAIL_LINE) {
            t->now[t->have++] = c < 0x20u || c == 0x7fu ? '?' : (char)c;
        }
    }
}

void tail_end(struct tail *t) {
    finish_line(t);
}

const char *tail_line(const struct tail *t, uint32_t i) {
    uint32_t shown = t->kept < TAIL_LINES ? t->kept : TAIL_LINES;
    return i < shown ? t->line[(t->kept - shown + i) % TAIL_LINES] : "";
}

uint32_t tail_text(const struct tail *t, char *out, size_t room) {
    uint32_t shown = t->kept < TAIL_LINES ? t->kept : TAIL_LINES;
    size_t made = 0;
    if (room != 0) {
        out[0] = '\0';
    }
    for (uint32_t i = 0; i < shown && made < room; i++) {
        int n = snprintf(out + made, room - made, "%s%s", i != 0 ? "\n" : "", tail_line(t, i));
        made += n > 0 ? (size_t)n : 0u;
    }
    return shown;
}
