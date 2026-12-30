#include "suggest.h"

#include <string.h>

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

static uint32_t least(uint32_t a, uint32_t b) {
    return a < b ? a : b;
}

/* One cell of the distance table: the cheapest of erasing, adding, changing, or swapping two neighbours. */
static uint32_t cell(const uint32_t *two_up, const uint32_t *up, const uint32_t *row, const char *a, const char *b, size_t i,
                     size_t j) {
    uint32_t change = up[j - 1] + (lower(a[i - 1]) != lower(b[j - 1]) ? 1u : 0u);
    uint32_t best = least(least(up[j] + 1u, row[j - 1] + 1u), change);
    if (i > 1 && j > 1 && lower(a[i - 1]) == lower(b[j - 2]) && lower(a[i - 2]) == lower(b[j - 1])) {
        best = least(best, two_up[j - 2] + 1u);
    }
    return best;
}

uint32_t suggest_distance(const char *a, size_t an, const char *b, size_t bn) {
    uint32_t rows[3][SUGGEST_WORD_MAX + 1u];
    if (an > SUGGEST_WORD_MAX || bn > SUGGEST_WORD_MAX) {
        return SUGGEST_FAR;
    }
    for (size_t j = 0; j <= bn; j++) {
        rows[0][j] = (uint32_t)j;
    }
    for (size_t i = 1; i <= an; i++) {
        uint32_t *row = rows[i % 3u], *up = rows[(i + 2u) % 3u], *two_up = rows[(i + 1u) % 3u];
        row[0] = (uint32_t)i;
        for (size_t j = 1; j <= bn; j++) {
            row[j] = cell(two_up, up, row, a, b, i, j);
        }
    }
    return rows[an % 3u][bn];
}

uint32_t suggest_allowance(size_t n) {
    return n <= 1u ? 0u : n <= 5u ? 1u : 2u;
}

void suggest_weigh(struct suggest_best *best, const char *typed, size_t n, const char *known) {
    uint32_t distance;
    if (known == NULL) {
        return;
    }
    distance = suggest_distance(typed, n, known, strlen(known));
    if (distance <= suggest_allowance(n) && (best->word == NULL || distance < best->distance)) {
        best->word = known;
        best->distance = distance;
    }
}
