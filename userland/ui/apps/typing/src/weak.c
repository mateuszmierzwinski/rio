#include "weak.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* One key's weight from its strikes. */
static uint32_t weight_of(uint32_t hits, uint32_t misses) {
    uint64_t strikes = (uint64_t)hits + misses;
    uint64_t weight;
    if (strikes < WEAK_JUDGED_FROM) {
        return WEAK_WEIGHT_NEW;
    }
    weight = 1u + (uint64_t)misses * 20u / strikes;
    return weight > WEAK_WEIGHT_MOST ? WEAK_WEIGHT_MOST : (uint32_t)weight;
}

void weak_weights(const uint32_t *hits, const uint32_t *misses, const struct keyset *keys, uint32_t *weight) {
    for (uint32_t ch = 0; ch < KEYSET_CODES; ch++) {
        weight[ch] = keyset_has(keys, (char)ch) ? weight_of(hits[ch], misses[ch]) : 0;
    }
}

/* A character's weight; 1 without a table, 0 for what is no key. */
static uint32_t weight_at(const uint32_t *weight, char ch) {
    if (!keyset_is_key(ch)) {
        return 0;
    }
    return weight != NULL ? weight[(uint32_t)ch] : 1u;
}

static uint64_t weights_sum(const uint32_t *weight, const char *among) {
    uint64_t sum = 0;
    for (size_t i = 0; among[i] != '\0'; i++) {
        sum += weight_at(weight, among[i]);
    }
    return sum;
}

char weak_pick(const uint32_t *weight, const char *among, uint32_t roll) {
    uint64_t sum = weights_sum(weight, among), at;
    if (among[0] == '\0') {
        return 0;
    }
    if (sum == 0) {
        return among[roll % strlen(among)];
    }
    at = roll % sum;
    for (size_t i = 0; among[i] != '\0'; i++) {
        uint32_t w = weight_at(weight, among[i]);
        if (at < w) {
            return among[i];
        }
        at -= w;
    }
    return among[0];
}

/* Whether `ch` is among the first `count` characters of `out`. */
static bool is_taken(const char *out, uint32_t count, char ch) {
    for (uint32_t i = 0; i < count; i++) {
        if (out[i] == ch) {
            return true;
        }
    }
    return false;
}

/* The key missed most that is not taken yet, or 0 when no other was missed. */
static char next_most_missed(const uint32_t *missed, const char *out, uint32_t count) {
    char best = 0;
    for (int ch = KEYSET_FIRST; ch <= KEYSET_LAST; ch++) {
        bool more = best == 0 || missed[ch] > missed[(uint32_t)best];
        if (missed[ch] != 0 && more && !is_taken(out, count, (char)ch)) {
            best = (char)ch;
        }
    }
    return best;
}

uint32_t weak_most_missed(const uint32_t *missed, char *out, uint32_t most) {
    uint32_t count = 0;
    while (count < most) {
        char next = next_most_missed(missed, out, count);
        if (next == 0) {
            break;
        }
        out[count++] = next;
    }
    out[count] = '\0';
    return count;
}
