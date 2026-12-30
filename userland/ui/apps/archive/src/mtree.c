#include "mtree.h"

#include <string.h>

#define HEADER "#mtree"

void mtree_init(struct mtree *m) {
    m->have = 0, m->overlong = false, m->state = MTREE_NEW, m->refused = 0;
}

static bool is_octal(char c) {
    return c >= '0' && c <= '7';
}

/* The byte a backslash and three octal digits stand for, or -1 for anything else after the backslash. */
static int escaped_byte(const char *at, size_t left) {
    int value;
    if (left < 4 || !is_octal(at[1]) || !is_octal(at[2]) || !is_octal(at[3])) {
        return -1;
    }
    value = (at[1] - '0') * 64 + (at[2] - '0') * 8 + (at[3] - '0');
    return value > 0 && value <= 255 ? value : -1;
}

bool mtree_unescape(const char *word, size_t length, char *out, size_t room) {
    size_t made = 0;
    for (size_t i = 0; i < length; i++) {
        int byte = (unsigned char)word[i];
        if (word[i] == '\\') {
            byte = escaped_byte(word + i, length - i);
            i += 3;
        }
        if (byte <= 0 || made + 1u >= room) {
            return false;
        }
        out[made++] = (char)byte;
    }
    if (room == 0) {
        return false;
    }
    out[made] = '\0';
    return true;
}

/* A whole number in decimal digits and nothing else. False when it is none, or does not fit. */
static bool whole_number(const char *text, size_t length, uint64_t *out) {
    uint64_t value = 0;
    if (length == 0) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        uint64_t digit = (uint64_t)(text[i] - '0');
        if (text[i] < '0' || text[i] > '9' || value > (UINT64_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
    }
    *out = value;
    return true;
}

static bool all_digits(const char *text, size_t length) {
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    return true;
}

/* A time as the writer gives it: seconds, then a dot and a fraction that is dropped; a minus before it is allowed. */
static bool a_time(const char *text, size_t length, int64_t *out) {
    bool minus = length > 0 && text[0] == '-';
    size_t start = minus ? 1u : 0u, dot = start;
    uint64_t seconds;
    while (dot < length && text[dot] != '.') {
        dot++;
    }
    if (!whole_number(text + start, dot - start, &seconds) || seconds > (uint64_t)INT64_MAX) {
        return false;
    }
    if (dot < length && !all_digits(text + dot + 1u, length - dot - 1u)) {
        return false;
    }
    *out = minus ? -(int64_t)seconds : (int64_t)seconds;
    return true;
}

static enum entry_type a_type(const char *text, size_t length) {
    if (length == 4 && memcmp(text, "file", 4) == 0) {
        return ENTRY_FILE;
    }
    if (length == 3 && memcmp(text, "dir", 3) == 0) {
        return ENTRY_DIR;
    }
    return length == 4 && memcmp(text, "link", 4) == 0 ? ENTRY_LINK : ENTRY_OTHER;
}

/* Whether the word is `key` and an equals sign; *value and *left are then what follows. */
static bool is_key(const char *word, size_t length, const char *key, const char **value, size_t *left) {
    size_t n = strlen(key);
    if (length <= n || memcmp(word, key, n) != 0 || word[n] != '=') {
        return false;
    }
    *value = word + n + 1u, *left = length - n - 1u;
    return true;
}

/* One "key=value" word taken into the entry. False when a value it knows is not well made; a key it does not know is skipped. */
static bool take_keyword(const char *word, size_t length, struct entry_fields *fields, char *link) {
    const char *value;
    size_t left;
    if (is_key(word, length, "type", &value, &left)) {
        fields->type = a_type(value, left);
    } else if (is_key(word, length, "size", &value, &left)) {
        return whole_number(value, left, &fields->size);
    } else if (is_key(word, length, "time", &value, &left)) {
        return a_time(value, left, &fields->time);
    } else if (is_key(word, length, "link", &value, &left)) {
        fields->link = link;
        return mtree_unescape(value, left, link, ENTRY_NAME_MAX);
    }
    return true;
}

static bool is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

/* The next word of the line from *at on: where it starts, and its length (0 at the line's end). *at moves past it. */
static const char *next_word(const char *line, size_t length, size_t *at, size_t *word_length) {
    size_t start;
    while (*at < length && is_blank(line[*at])) {
        (*at)++;
    }
    start = *at;
    while (*at < length && !is_blank(line[*at])) {
        (*at)++;
    }
    *word_length = *at - start;
    return line + start;
}

/* The name's "./" at the front and its slashes at the end taken off, in place. False when nothing is left ("." or "./"). */
static bool trim_name(char *name) {
    size_t length = strlen(name), skip = 0;
    while (name[skip] == '.' && name[skip + 1u] == '/') {
        skip += 2u;
        while (name[skip] == '/') {
            skip++;
        }
    }
    while (length > skip + 1u && name[length - 1u] == '/') {
        length--;
    }
    memmove(name, name + skip, length - skip);
    name[length - skip] = '\0';
    return name[0] != '\0' && strcmp(name, ".") != 0;
}

bool mtree_line(const char *line, size_t length, struct entry_fields *fields, char *name, char *link) {
    size_t at = 0, word_length;
    const char *word = next_word(line, length, &at, &word_length);
    if (word_length == 0 || word[0] == '#' || word[0] == '/' || memchr(line, '\0', length) != NULL) {
        return false;
    }
    if (!mtree_unescape(word, word_length, name, ENTRY_NAME_MAX) || !trim_name(name)) {
        return false;
    }
    *fields = (struct entry_fields){.name = name, .type = ENTRY_FILE};
    for (word = next_word(line, length, &at, &word_length); word_length != 0; word = next_word(line, length, &at, &word_length)) {
        if (!take_keyword(word, word_length, fields, link)) {
            return false;
        }
    }
    return true;
}

/* Whether a line is only blanks or a comment: skipped, and not counted as refused. */
static bool says_nothing(const char *line, size_t length) {
    size_t at = 0, word_length;
    const char *word = next_word(line, length, &at, &word_length);
    return word_length == 0 || word[0] == '#' || word[0] == '/';
}

/* Whether a line is the listing's first: "#mtree" and nothing, or a blank, after it. */
static bool is_the_header(const char *line, size_t length) {
    size_t n = strlen(HEADER);
    return length >= n && memcmp(line, HEADER, n) == 0 && (length == n || is_blank(line[n]));
}

/* The line gathered so far is whole. The first that says anything must be
 * the header, or this is no listing; after it a line becomes an entry, is
 * counted as refused, or says nothing. */
static void finish_line(struct mtree *m, struct entries *out) {
    char name[ENTRY_NAME_MAX], link[ENTRY_NAME_MAX];
    struct entry_fields fields;
    bool dropped = m->overlong;
    size_t length = m->have;
    m->have = 0, m->overlong = false;
    if (m->state == MTREE_NEW && (dropped || length != 0)) {
        m->state = !dropped && is_the_header(m->line, length) ? MTREE_READING : MTREE_NOT_MTREE;
    } else if (m->state != MTREE_READING) {
        return;
    } else if (dropped) {
        m->refused++;
    } else if (mtree_line(m->line, length, &fields, name, link)) {
        (void)entries_add(out, &fields);
    } else if (!says_nothing(m->line, length)) {
        m->refused++;
    }
}

/* One byte of the listing. A newline after a backslash joins two lines (the writer folds long ones). */
static void take_byte(struct mtree *m, char byte, struct entries *out) {
    if (byte == '\n' && m->have > 0 && m->line[m->have - 1u] == '\\' && !m->overlong) {
        m->have--;
    } else if (byte == '\n') {
        finish_line(m, out);
    } else if (m->have >= MTREE_LINE_MAX) {
        m->overlong = true;
    } else {
        m->line[m->have++] = byte;
    }
}

void mtree_feed(struct mtree *m, const char *bytes, size_t n, struct entries *out) {
    for (size_t i = 0; i < n; i++) {
        take_byte(m, bytes[i], out);
    }
}

void mtree_end(struct mtree *m, struct entries *out) {
    if (m->have != 0 || m->overlong) {
        finish_line(m, out);
    }
}
