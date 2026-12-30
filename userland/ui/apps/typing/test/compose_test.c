/* compose: a text never asks for a key outside the set, keeps its length, and leans to weak keys. */
#include "compose.h"

#include <string.h>

#include "check.h"

static struct compose_request request_for(const char *keys, uint32_t seed, size_t length) {
    struct compose_request r = {{{0, 0}}, NULL, seed, length};
    keyset_add(&r.keys, ' ');
    keyset_add_text(&r.keys, keys);
    return r;
}

static uint32_t count_of(const char *text, char ch) {
    uint32_t count = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        count += text[i] == ch ? 1u : 0u;
    }
    return count;
}

static void test_words_from_the_home_row(void) {
    struct compose_request r = request_for("asdfghjkl;", 5, 80);
    char text[128];
    size_t length = compose_text(&r, text, sizeof text);
    CHECK(length >= 60 && length <= 80 && strlen(text) == length);
    CHECK(keyset_covers(&r.keys, text) && text[0] != ' ' && text[length - 1u] != ' ' && strstr(text, "  ") == NULL);
}

static void test_syllables_when_words_are_few(void) {
    struct compose_request r = request_for("fj", 9, 40);
    char text[64];
    size_t length = compose_text(&r, text, sizeof text);
    CHECK(length >= 30 && length <= 40 && keyset_covers(&r.keys, text) && count_of(text, 'f') != 0 && count_of(text, 'j') != 0);
}

static void test_capitals_marks_and_digits_once_taught(void) {
    struct compose_request r = request_for("abcdefghijklmnopqrstuvwxyzTHS.,?47", 3, 400);
    char text[512];
    bool capital = false, mark = false, digit = false;
    size_t length = compose_text(&r, text, sizeof text);
    for (size_t i = 0; i < length; i++) {
        capital = capital || text[i] == 'T' || text[i] == 'H' || text[i] == 'S';
        mark = mark || text[i] == '.' || text[i] == ',' || text[i] == '?';
        digit = digit || text[i] == '4' || text[i] == '7';
    }
    CHECK(length > 350 && keyset_covers(&r.keys, text) && capital && mark && digit);
}

static void test_the_same_request_the_same_text(void) {
    struct compose_request r = request_for("asdfjkl;eiru", 77, 100);
    char one[128], two[128], other[128];
    (void)compose_text(&r, one, sizeof one);
    (void)compose_text(&r, two, sizeof two);
    r.seed = 78;
    (void)compose_text(&r, other, sizeof other);
    CHECK(strcmp(one, two) == 0 && strcmp(one, other) != 0);
}

static void test_weak_keys_come_more_often(void) {
    static uint32_t weight[KEYSET_CODES];
    struct compose_request r = request_for("abcdefghijklmnopqrstuvwxyz", 11, 480);
    char plain[512], leaning[512];
    for (uint32_t ch = 0; ch < KEYSET_CODES; ch++) {
        weight[ch] = 1;
    }
    weight['z'] = weight['x'] = 10;
    (void)compose_text(&r, plain, sizeof plain);
    r.weight = weight;
    (void)compose_text(&r, leaning, sizeof leaning);
    CHECK(count_of(leaning, 'z') + count_of(leaning, 'x') > 2u * (count_of(plain, 'z') + count_of(plain, 'x')));
}

static void test_no_keys_and_no_room(void) {
    struct compose_request none = request_for("", 1, 50), some = request_for("fj", 1, 50);
    char text[8] = "zzzzzzz";
    CHECK(compose_text(&none, text, sizeof text) == 0 && text[0] == '\0');
    CHECK(compose_text(&some, text, 0) == 0);
    CHECK(compose_text(&some, text, 1) == 0 && text[0] == '\0');
    CHECK(compose_text(&some, text, sizeof text) <= 7 && strlen(text) <= 7);
    some.length = 0;
    CHECK(compose_text(&some, text, sizeof text) == 0);
}

int main(void) {
    RUN(test_words_from_the_home_row);
    RUN(test_syllables_when_words_are_few);
    RUN(test_capitals_marks_and_digits_once_taught);
    RUN(test_the_same_request_the_same_text);
    RUN(test_weak_keys_come_more_often);
    RUN(test_no_keys_and_no_room);
    return check_failures != 0;
}
