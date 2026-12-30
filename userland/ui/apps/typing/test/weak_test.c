/* weak: weights from strikes, the weighted choice, the keys missed most. */
#include "weak.h"

#include <string.h>

#include "check.h"

static uint32_t hits[KEYSET_CODES], misses[KEYSET_CODES], weight[KEYSET_CODES];

static void clear(void) {
    memset(hits, 0, sizeof hits);
    memset(misses, 0, sizeof misses);
    memset(weight, 0, sizeof weight);
}

static void test_weights_follow_the_share_of_misses(void) {
    struct keyset keys = {{0, 0}};
    clear();
    keyset_add_text(&keys, "abcd");
    hits['a'] = 100;
    hits['b'] = 90, misses['b'] = 10;
    hits['c'] = 10, misses['c'] = 90;
    hits['z'] = 1, misses['z'] = 50;
    weak_weights(hits, misses, &keys, weight);
    CHECK(weight['a'] == 1 && weight['b'] == 3 && weight['c'] == WEAK_WEIGHT_MOST && weight['d'] == WEAK_WEIGHT_NEW);
    CHECK(weight['z'] == 0 && weight[' '] == 0); /* not in the set */
}

static void test_counts_at_their_limits(void) {
    struct keyset keys = {{0, 0}};
    clear();
    keyset_add_text(&keys, "ab");
    hits['a'] = UINT32_MAX, misses['a'] = UINT32_MAX;
    misses['b'] = UINT32_MAX;
    weak_weights(hits, misses, &keys, weight);
    CHECK(weight['a'] == WEAK_WEIGHT_MOST && weight['b'] == WEAK_WEIGHT_MOST);
}

static void test_the_weak_key_is_picked_more_often(void) {
    uint32_t picked[KEYSET_CODES] = {0};
    clear();
    weight['a'] = 1, weight['b'] = 9;
    for (uint32_t roll = 0; roll < 1000; roll++) {
        picked[(uint32_t)weak_pick(weight, "ab", roll)]++;
    }
    CHECK(picked['a'] == 100 && picked['b'] == 900);
    CHECK(weak_pick(NULL, "xyz", 0) == 'x' && weak_pick(NULL, "xyz", 5) == 'z');
}

static void test_picking_from_nothing(void) {
    clear();
    CHECK(weak_pick(weight, "", 7) == 0 && weak_pick(NULL, "", 7) == 0);
    CHECK(weak_pick(weight, "ab", 3) == 'b'); /* all weights 0: all alike */
    CHECK(weak_pick(weight, "\t", 3) == '\t'); /* nothing but what is no key: still an answer from the text */
}

static void test_the_keys_missed_most(void) {
    char out[4];
    clear();
    misses['k'] = 5, misses['a'] = 9, misses[';'] = 5, misses['q'] = 1;
    CHECK(weak_most_missed(misses, out, 3) == 3 && strcmp(out, "a;k") == 0);
    CHECK(weak_most_missed(misses, out, 1) == 1 && strcmp(out, "a") == 0);
}

static void test_nothing_missed(void) {
    char out[4] = "zzz";
    clear();
    CHECK(weak_most_missed(misses, out, 3) == 0 && out[0] == '\0');
    misses['e'] = 2;
    CHECK(weak_most_missed(misses, out, 3) == 1 && strcmp(out, "e") == 0);
    CHECK(weak_most_missed(misses, out, 0) == 0 && out[0] == '\0');
}

int main(void) {
    RUN(test_weights_follow_the_share_of_misses);
    RUN(test_counts_at_their_limits);
    RUN(test_the_weak_key_is_picked_more_often);
    RUN(test_picking_from_nothing);
    RUN(test_the_keys_missed_most);
    RUN(test_nothing_missed);
    return check_failures != 0;
}
