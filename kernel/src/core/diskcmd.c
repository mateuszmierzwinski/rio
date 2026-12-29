#include "core/diskcmd.h"

#include <stddef.h>

#include "core/errno.h"

/* The text being read, and how far the reading has come. */
struct reader {
    const char *text;
    uint32_t n, at;
};

static void skip_spaces(struct reader *r) {
    while (r->at < r->n && r->text[r->at] == ' ') {
        r->at++;
    }
}

static bool ends_word(char c) {
    return c == ' ' || c == '\n' || c == '\0';
}

static bool at_end(struct reader *r) {
    skip_spaces(r);
    return r->at >= r->n || r->text[r->at] == '\n' || r->text[r->at] == '\0';
}

/* The next word into `out` (at most `room - 1` characters). False when
 * there is none or it is longer. */
static bool word(struct reader *r, char *out, uint32_t room) {
    uint32_t len = 0;
    if (at_end(r)) {
        return false;
    }
    while (r->at < r->n && !ends_word(r->text[r->at])) {
        if (len + 1u >= room) {
            return false;
        }
        out[len++] = r->text[r->at++];
    }
    out[len] = '\0';
    return true;
}

static bool same(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

/* A decimal number from `*s`, which is left past it. False for none, or
 * one too large for 64 bits. */
static bool number(const char **s, uint64_t *out) {
    uint64_t v = 0;
    const char *p = *s;
    for (; *p >= '0' && *p <= '9'; p++) {
        if (v > (UINT64_MAX - 9u) / 10u) {
            return false;
        }
        v = v * 10u + (uint64_t)(*p - '0');
    }
    *out = v;
    if (p == *s) {
        return false;
    }
    *s = p;
    return true;
}

/* One partition: <first>+<sectors>:<x|f>. */
static bool partition_word(const char *w, struct partition *out) {
    uint64_t first = 0, sectors = 0;
    if (!number(&w, &first) || *w++ != '+' || !number(&w, &sectors) || *w++ != ':' ||
        (w[0] != 'x' && w[0] != 'f') || w[1] != '\0') {
        return false;
    }
    *out = (struct partition){.first = first, .sectors = sectors, .present = true,
                              .fat = w[0] == 'f'};
    return true;
}

static int parse_table(struct reader *r, struct diskcmd *c) {
    char w[48];
    if (!word(r, w, sizeof w)) {
        return KERR_INVAL;
    }
    c->table.kind = same(w, "gpt") ? PARTITION_TABLE_GPT
                                   : (same(w, "dos") ? PARTITION_TABLE_DOS : PARTITION_TABLE_NONE);
    if (c->table.kind == PARTITION_TABLE_NONE) {
        return same(w, "none") && at_end(r) ? KERR_OK : KERR_INVAL;
    }
    while (!at_end(r)) {
        if (c->table.count == PARTITION_MAX || !word(r, w, sizeof w) ||
            !partition_word(w, &c->table.part[c->table.count])) {
            return KERR_INVAL;
        }
        c->table.count++;
    }
    return KERR_OK;
}

static bool label_ok(const char *label, bool fat) {
    uint32_t n = 0;
    for (; label[n] != '\0'; n++) {
        char ch = label[n];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
              ch == '-' || ch == '_')) {
            return false;
        }
    }
    return n <= (fat ? 11u : DISKCMD_LABEL_MAX);
}

static int parse_format(struct reader *r, struct diskcmd *c) {
    char kind[8];
    if (!word(r, kind, sizeof kind) || !(same(kind, "xfs") || same(kind, "vfat"))) {
        return KERR_INVAL;
    }
    c->fat = kind[0] == 'v';
    if (at_end(r)) {
        return KERR_OK;
    }
    return word(r, c->label, sizeof c->label) && label_ok(c->label, c->fat) && at_end(r)
               ? KERR_OK
               : KERR_INVAL;
}

int diskcmd_parse(const char *text, uint32_t n, struct diskcmd *out) {
    struct reader r = {text, n, 0};
    char verb[8];
    *out = (struct diskcmd){0};
    if (!word(&r, verb, sizeof verb) || !word(&r, out->target, sizeof out->target)) {
        return KERR_INVAL;
    }
    if (same(verb, "table")) {
        out->verb = DISKCMD_TABLE;
        return parse_table(&r, out);
    }
    if (same(verb, "format")) {
        out->verb = DISKCMD_FORMAT;
        return parse_format(&r, out);
    }
    if (same(verb, "eject") || same(verb, "check") || same(verb, "repair")) {
        out->verb = same(verb, "eject") ? DISKCMD_EJECT : (same(verb, "check") ? DISKCMD_CHECK : DISKCMD_REPAIR);
        return at_end(&r) ? KERR_OK : KERR_INVAL;
    }
    if (same(verb, "mount")) {
        out->verb = DISKCMD_MOUNT;
        return at_end(&r) ? KERR_OK : KERR_INVAL;
    }
    return KERR_INVAL;
}

bool diskcmd_keeps(const struct parttable *t, uint64_t first, uint64_t sectors) {
    for (uint32_t i = 0; i < t->count; i++) {
        if (t->part[i].first == first && t->part[i].sectors == sectors) {
            return true;
        }
    }
    return false;
}
