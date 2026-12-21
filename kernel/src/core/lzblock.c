#include "core/lzblock.h"

#include <stdbool.h>

#define MIN_MATCH 4u
#define LAST_LITERALS 5u   /* the format's: the last 5 bytes are literals */
#define MATCH_LIMIT 12u    /* the format's: no match starts in the last 12 */
#define MAX_OFFSET 65535u
#define NIBBLE_MAX 15u
#define HASH_SHIFT 20u     /* 32 - log2(LZB_TABLE_ENTRIES) */
#define HASH_PRIME 2654435761u /* Knuth's multiplicative hash */

/* ── compressing ───────────────────────────────────────────────────────── */

/* Where the compressor writes, and whether it still fits. */
struct out {
    uint8_t *p;
    size_t at;
    size_t cap;
    bool full;
};

static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t hash_of(uint32_t v) {
    return (v * HASH_PRIME) >> HASH_SHIFT;
}

static void put_byte(struct out *o, uint8_t b) {
    if (o->at >= o->cap) {
        o->full = true;
        return;
    }
    o->p[o->at++] = b;
}

/* A count's continuation past the nibble's 15: bytes of 255, then the rest. */
static void put_length(struct out *o, size_t extra) {
    for (; extra >= 255u && !o->full; extra -= 255u) {
        put_byte(o, 255u);
    }
    put_byte(o, (uint8_t)extra);
}

static void put_literals(struct out *o, const uint8_t *src, size_t count) {
    if (count > o->cap - o->at) {
        o->full = true;
        return;
    }
    for (size_t i = 0; i < count; i++) {
        o->p[o->at + i] = src[i];
    }
    o->at += count;
}

/* One sequence: `count` literals from `lit`, then a match of `len` bytes
 * `offset` back (len 0: the last sequence, literals only). */
static void put_sequence(struct out *o, const uint8_t *lit, size_t count, uint32_t offset, size_t len) {
    size_t lit_nibble = count < NIBBLE_MAX ? count : NIBBLE_MAX;
    size_t match = len >= MIN_MATCH ? len - MIN_MATCH : 0u;
    size_t match_nibble = match < NIBBLE_MAX ? match : NIBBLE_MAX;
    put_byte(o, (uint8_t)(lit_nibble << 4 | (len != 0u ? match_nibble : 0u)));
    if (count >= NIBBLE_MAX) {
        put_length(o, count - NIBBLE_MAX);
    }
    put_literals(o, lit, count);
    if (len == 0u) {
        return;
    }
    put_byte(o, (uint8_t)(offset & 0xffu));
    put_byte(o, (uint8_t)(offset >> 8));
    if (match >= NIBBLE_MAX) {
        put_length(o, match - NIBBLE_MAX);
    }
}

/* How far src[at..] repeats src[from..], not past `end`. */
static size_t match_length(const uint8_t *src, size_t from, size_t at, size_t end) {
    size_t len = MIN_MATCH;
    while (at + len < end && src[from + len] == src[at + len]) {
        len++;
    }
    return len;
}

/* The earlier position the table holds for src[at..at+4), when it is a
 * usable match: within reach and the same four bytes. */
static bool earlier_match(const uint8_t *src, size_t at, uint32_t *table, size_t *from) {
    uint32_t word = read32(src + at);
    uint32_t h = hash_of(word);
    size_t cand = table[h];
    table[h] = (uint32_t)at;
    *from = cand;
    return cand < at && at - cand <= MAX_OFFSET && read32(src + cand) == word;
}

size_t lzb_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t table[LZB_TABLE_ENTRIES]) {
    struct out o = {dst, 0, cap, false};
    size_t anchor = 0, at = 0, from = 0;
    for (uint32_t i = 0; i < LZB_TABLE_ENTRIES; i++) {
        table[i] = 0;
    }
    while (n > MATCH_LIMIT && at < n - MATCH_LIMIT && !o.full) {
        if (!earlier_match(src, at, table, &from)) {
            at++;
            continue;
        }
        size_t len = match_length(src, from, at, n - LAST_LITERALS);
        put_sequence(&o, src + anchor, at - anchor, (uint32_t)(at - from), len);
        at += len;
        anchor = at;
    }
    put_sequence(&o, src + anchor, n - anchor, 0u, 0u);
    return o.full ? 0u : o.at;
}

/* ── decompressing ─────────────────────────────────────────────────────── */

/* Where the decompressor reads and writes. */
struct in {
    const uint8_t *src;
    size_t n;
    size_t ip;
    uint8_t *dst;
    size_t want;
    size_t op;
};

/* A count's continuation bytes, added to `base`. false when the input ends
 * first or the count passes what the output can still take. */
static bool read_length(struct in *s, size_t base, size_t *out) {
    size_t total = base;
    uint8_t b = 255u;
    while (b == 255u) {
        if (s->ip >= s->n) {
            return false;
        }
        b = s->src[s->ip++];
        total += b;
        if (total > s->want) {
            return false;
        }
    }
    *out = total;
    return true;
}

/* The sequence's literals, copied. */
static bool copy_literals(struct in *s, uint8_t token) {
    size_t count = token >> 4;
    if (count == NIBBLE_MAX && !read_length(s, count, &count)) {
        return false;
    }
    if (count > s->n - s->ip || count > s->want - s->op) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        s->dst[s->op + i] = s->src[s->ip + i];
    }
    s->ip += count;
    s->op += count;
    return true;
}

/* The sequence's match, copied byte by byte: it may overlap what it makes. */
static bool copy_match(struct in *s, uint8_t token) {
    size_t offset, len = token & NIBBLE_MAX;
    if (s->n - s->ip < 2u) {
        return false;
    }
    offset = (size_t)s->src[s->ip] | (size_t)s->src[s->ip + 1u] << 8;
    s->ip += 2u;
    if (offset == 0u || offset > s->op) {
        return false;
    }
    if (len == NIBBLE_MAX && !read_length(s, len, &len)) {
        return false;
    }
    len += MIN_MATCH;
    if (len > s->want - s->op) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        s->dst[s->op + i] = s->dst[s->op - offset + i];
    }
    s->op += len;
    return true;
}

int lzb_decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t want) {
    struct in s = {src, n, 0, dst, want, 0};
    while (s.ip < s.n) {
        uint8_t token = s.src[s.ip++];
        if (!copy_literals(&s, token)) {
            return -1;
        }
        if (s.ip == s.n) {
            return s.op == s.want ? 0 : -1; /* the last sequence: literals only */
        }
        if (!copy_match(&s, token)) {
            return -1;
        }
    }
    return -1; /* no input, or it ended on a match: the format ends on literals */
}
