#include "core/areapolicy.h"

#define HASH_TAG "@sha256:"
#define HASH_TAG_LEN 8u
#define HASH_HEX 64u

/* A word of a line: its bytes and their count. */
struct word {
    const char *at;
    size_t len;
};

static bool same(struct word w, const char *lit) {
    size_t i = 0;
    while (i < w.len && lit[i] != '\0' && w.at[i] == lit[i]) {
        i++;
    }
    return i == w.len && lit[i] == '\0';
}

static bool starts(struct word w, const char *lit, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (i >= w.len || w.at[i] != lit[i]) {
            return false;
        }
    }
    return true;
}

static bool is_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool areapolicy_name_ok(const char *name, size_t len) {
    bool after_word = false;
    if (len == 0 || len > AREAPOLICY_NAME_MAX) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        if (is_alnum(name[i])) {
            after_word = true;
        } else if ((name[i] == '.' || name[i] == '-' || name[i] == '_') && after_word) {
            after_word = false;
        } else {
            return false;
        }
    }
    return after_word; /* no separator at the end */
}

/* The words of a line, split on spaces and tabs; false for more than `max`
 * or a byte that does not belong in a line. */
static bool split(const char *text, size_t len, struct word *words, uint32_t max, uint32_t *n) {
    *n = 0;
    for (size_t i = 0; i < len;) {
        size_t start;
        if (text[i] == ' ' || text[i] == '\t') {
            i++;
            continue;
        }
        if (*n == max) {
            return false;
        }
        start = i;
        while (i < len && text[i] != ' ' && text[i] != '\t') {
            if ((unsigned char)text[i] < 0x21u || (unsigned char)text[i] > 0x7eu) {
                return false;
            }
            i++;
        }
        words[(*n)++] = (struct word){text + start, i - start};
    }
    return true;
}

/* size=N, N=K or N=M: decimal, no more than 9 digits, within 1 .. 64 MiB. */
static bool parse_size(struct word w, uint64_t *size) {
    uint64_t v = 0, unit = 1;
    size_t digits = 0;
    if (!starts(w, "size=", 5u)) {
        return false;
    }
    for (size_t i = 5; i < w.len; i++) {
        char c = w.at[i];
        if (c >= '0' && c <= '9' && unit == 1 && digits < 9) {
            v = v * 10u + (uint64_t)(c - '0'), digits++;
        } else if ((c == 'K' || c == 'M') && i == w.len - 1u && digits > 0) {
            unit = c == 'K' ? 1024u : 1024u * 1024u;
        } else {
            return false;
        }
    }
    *size = v * unit;
    return digits > 0 && *size >= 1u && *size <= AREAPOLICY_SIZE_MAX;
}

static int hex_value(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* 64 lowercase hex digits into 32 bytes. */
static bool parse_hash(const char *hex, uint8_t out[32]) {
    for (size_t i = 0; i < 32u; i++) {
        int hi = hex_value(hex[2 * i]), lo = hex_value(hex[2 * i + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

/* An absolute path with no "..", "." or empty component. */
static bool path_ok(const char *p, size_t len) {
    size_t component = 0;
    if (len < 2 || len > AREAPOLICY_PATH_MAX || p[0] != '/' || p[len - 1u] == '/') {
        return false;
    }
    for (size_t i = 1; i <= len; i++) {
        if (i == len || p[i] == '/') {
            size_t n = i - component - 1u;
            const char *c = p + component + 1u;
            if (n == 0 || (n == 1 && c[0] == '.') || (n == 2 && c[0] == '.' && c[1] == '.')) {
                return false;
            }
            component = i;
        } else if (p[i] == '@') {
            return false;
        }
    }
    return true;
}

/* The role a member word starts with, for an area or for a port: the length
 * of its "xx=" prefix, or 0 when it is none of that line's roles. */
static size_t member_role(struct word w, bool port, struct areapolicy_member *m) {
    m->owns = false;
    if (!port && (starts(w, "rw=", 3u) || starts(w, "ro=", 3u))) {
        m->writes = w.at[1] == 'w';
        return 3u;
    }
    if (port && starts(w, "send=", 5u)) {
        m->writes = true;
        return 5u;
    }
    if (port && starts(w, "owner=", 6u)) {
        m->writes = false, m->owns = true;
        return 6u;
    }
    return 0;
}

static bool parse_member(struct word w, bool port, struct areapolicy_member *m) {
    size_t prefix = member_role(w, port, m), path_len;
    if (prefix == 0) {
        return false;
    }
    path_len = w.len - prefix;
    m->measured = path_len > HASH_TAG_LEN + HASH_HEX &&
                  starts((struct word){w.at + w.len - HASH_HEX - HASH_TAG_LEN, HASH_TAG_LEN}, HASH_TAG, HASH_TAG_LEN);
    if (m->measured) {
        path_len -= HASH_TAG_LEN + HASH_HEX;
        if (!parse_hash(w.at + w.len - HASH_HEX, m->sha256)) {
            return false;
        }
    }
    if (!path_ok(w.at + prefix, path_len)) {
        return false;
    }
    for (size_t i = 0; i < path_len; i++) {
        m->path[i] = w.at[prefix + i];
    }
    m->path[path_len] = '\0';
    return true;
}

/* words[first..n) as the line's members; -1 when any is not one. */
static int parse_members(const struct word *words, uint32_t first, uint32_t n, bool port, struct areapolicy_line *out) {
    if (n <= first || n - first > AREAPOLICY_MEMBERS_MAX) {
        return -1;
    }
    out->members = n - first;
    for (uint32_t i = 0; i < out->members; i++) {
        if (!parse_member(words[first + i], port, &out->member[i])) {
            return -1;
        }
    }
    return 0;
}

static bool take_name(struct word w, struct areapolicy_line *out) {
    if (!areapolicy_name_ok(w.at, w.len)) {
        return false;
    }
    for (size_t i = 0; i < w.len; i++) {
        out->name[i] = w.at[i];
    }
    out->name[w.len] = '\0';
    return true;
}

static int parse_area(const struct word *words, uint32_t n, struct areapolicy_line *out) {
    if (n < 3u || !parse_size(words[2], &out->size)) {
        return -1;
    }
    out->op = AREAPOLICY_AREA;
    return parse_members(words, 3u, n, false, out);
}

/* A port: its members, of which at least one owner. */
static int parse_port(const struct word *words, uint32_t n, struct areapolicy_line *out) {
    bool owned = false;
    out->op = AREAPOLICY_PORT, out->size = 0;
    if (parse_members(words, 2u, n, true, out) != 0) {
        return -1;
    }
    for (uint32_t i = 0; i < out->members; i++) {
        owned = owned || out->member[i].owns;
    }
    return owned ? 0 : -1;
}

int areapolicy_parse(const char *text, size_t len, struct areapolicy_line *out) {
    struct word words[3u + AREAPOLICY_MEMBERS_MAX];
    uint32_t n;
    if (text == NULL || out == NULL) {
        return -1;
    }
    if (len > 0 && text[len - 1u] == '\n') {
        len--;
    }
    if (!split(text, len, words, 3u + AREAPOLICY_MEMBERS_MAX, &n) || n < 2 || !take_name(words[1], out)) {
        return -1;
    }
    if (same(words[0], "drop")) {
        out->op = AREAPOLICY_DROP, out->members = 0, out->size = 0;
        return n == 2 ? 0 : -1;
    }
    if (same(words[0], "port")) {
        return parse_port(words, n, out);
    }
    return same(words[0], "area") ? parse_area(words, n, out) : -1;
}
