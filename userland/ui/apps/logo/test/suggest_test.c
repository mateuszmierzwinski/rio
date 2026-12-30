/* suggest: the edit distance, and which known word is near enough to be meant. */
#include "suggest.h"

#include <string.h>

#include "check.h"

#define D(a, b) suggest_distance(a, strlen(a), b, strlen(b))

static void test_distance(void) {
    CHECK(D("square", "square") == 0 && D("", "") == 0);
    CHECK(D("sqare", "square") == 1);  /* a letter dropped */
    CHECK(D("squarre", "square") == 1); /* a letter added */
    CHECK(D("sqiare", "square") == 1);  /* a letter changed */
    CHECK(D("sqaure", "square") == 1);  /* two neighbours swapped */
    CHECK(D("SQUARE", "square") == 0);  /* case does not count */
    CHECK(D("", "abc") == 3 && D("abc", "") == 3 && D("cat", "dog") == 3);
}

static void test_distance_of_long_words_is_far(void) {
    char longer[SUGGEST_WORD_MAX + 2u];
    memset(longer, 'a', sizeof longer - 1u);
    longer[sizeof longer - 1u] = '\0';
    CHECK(D(longer, "a") == SUGGEST_FAR && D("a", longer) == SUGGEST_FAR);
    CHECK(suggest_distance(longer, SUGGEST_WORD_MAX, longer, SUGGEST_WORD_MAX) == 0);
}

static void test_allowance(void) {
    CHECK(suggest_allowance(1) == 0 && suggest_allowance(2) == 1 && suggest_allowance(5) == 1 && suggest_allowance(6) == 2);
}

static void test_the_nearest_is_kept(void) {
    struct suggest_best best = {NULL, 0};
    suggest_weigh(&best, "sqare", 5, "circle");
    CHECK(best.word == NULL); /* too far */
    suggest_weigh(&best, "sqare", 5, "spare");
    CHECK(best.word != NULL && strcmp(best.word, "spare") == 0 && best.distance == 1);
    suggest_weigh(&best, "sqare", 5, "squares");
    CHECK(strcmp(best.word, "spare") == 0); /* not nearer: the first stays */
    suggest_weigh(&best, "sqare", 5, NULL);
    CHECK(strcmp(best.word, "spare") == 0);
}

static void test_a_short_word_is_not_guessed_at(void) {
    struct suggest_best best = {NULL, 0};
    suggest_weigh(&best, "x", 1, "y");
    CHECK(best.word == NULL); /* one letter: anything would be near */
    suggest_weigh(&best, "fe", 2, "fd");
    CHECK(best.word != NULL);
}

int main(void) {
    RUN(test_distance);
    RUN(test_distance_of_long_words_is_far);
    RUN(test_allowance);
    RUN(test_the_nearest_is_kept);
    RUN(test_a_short_word_is_not_guessed_at);
    return check_failures != 0;
}
