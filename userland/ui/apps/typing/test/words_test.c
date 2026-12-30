/* words: the list is plain small letters without repeats, and filtering keeps only what the keys can type. */
#include "words.h"

#include <string.h>

#include "check.h"

static void test_the_list_is_plain(void) {
    CHECK(words_count() >= 300 && words_count() <= WORDS_MOST);
    for (uint32_t i = 0; i < words_count(); i++) {
        const char *word = words_at(i);
        size_t length = strlen(word);
        CHECK(length >= 1 && length <= WORDS_LENGTH_MAX);
        for (size_t at = 0; at < length; at++) {
            CHECK(word[at] >= 'a' && word[at] <= 'z');
        }
        for (uint32_t other = 0; other < i; other++) {
            CHECK(strcmp(word, words_at(other)) != 0);
        }
    }
    CHECK(strcmp(words_at(words_count()), "") == 0);
}

static void test_filtering_to_the_home_row(void) {
    static uint16_t found[WORDS_MOST];
    struct keyset home = {{0, 0}};
    uint32_t count;
    keyset_add_text(&home, "asdfjkl;");
    count = words_filter(&home, found, WORDS_MOST);
    CHECK(count >= 10 && count < words_count());
    for (uint32_t i = 0; i < count; i++) {
        CHECK(keyset_covers(&home, words_at(found[i])));
        CHECK(i == 0 || found[i] > found[i - 1u]);
    }
}

static void test_filtering_with_too_few_keys_or_no_room(void) {
    uint16_t found[4] = {9, 9, 9, 9};
    struct keyset keys = {{0, 0}};
    CHECK(words_filter(&keys, found, 4) == 0);
    keyset_add_text(&keys, "fj");
    CHECK(words_filter(&keys, found, 4) == 0 && found[0] == 9);
    keyset_add_text(&keys, "abcdefghijklmnopqrstuvwxyz");
    CHECK(words_filter(&keys, found, 4) == 4 && words_filter(&keys, found, 0) == 0);
}

int main(void) {
    RUN(test_the_list_is_plain);
    RUN(test_filtering_to_the_home_row);
    RUN(test_filtering_with_too_few_keys_or_no_room);
    return check_failures != 0;
}
