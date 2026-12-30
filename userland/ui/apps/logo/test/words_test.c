/* words: the one table of names, short forms, C-like names and colours. */
#include "words.h"

#include <string.h>

#include "check.h"

#define FIND(s) words_find(s, strlen(s))
#define FIND_C(s) words_find_c(s, strlen(s))

static void test_long_and_short_names(void) {
    CHECK(FIND("forward") == W_FORWARD && FIND("fd") == W_FORWARD && FIND("back") == W_BACK && FIND("bk") == W_BACK);
    CHECK(FIND("left") == W_LEFT && FIND("lt") == W_LEFT && FIND("right") == W_RIGHT && FIND("rt") == W_RIGHT);
    CHECK(FIND("penup") == W_PENUP && FIND("pu") == W_PENUP && FIND("pendown") == W_PENDOWN && FIND("pd") == W_PENDOWN);
    CHECK(FIND("clearscreen") == W_CLEARSCREEN && FIND("cs") == W_CLEARSCREEN && FIND("clean") == W_CLEAN);
    CHECK(FIND("hideturtle") == W_HIDETURTLE && FIND("ht") == W_HIDETURTLE && FIND("st") == W_SHOWTURTLE);
    CHECK(FIND("setpencolor") == W_SETPENCOLOR && FIND("setpc") == W_SETPENCOLOR && FIND("seth") == W_SETHEADING);
    CHECK(FIND("repeat") == W_REPEAT && FIND("to") == W_TO && FIND("end") == W_END && FIND("make") == W_MAKE);
}

static void test_any_case(void) {
    CHECK(FIND("FORWARD") == W_FORWARD && FIND("Fd") == W_FORWARD && FIND("RePeAt") == W_REPEAT);
}

static void test_unknown_names(void) {
    CHECK(FIND("") == W_NONE && FIND("forwar") == W_NONE && FIND("forwards") == W_NONE && FIND("f d") == W_NONE);
    CHECK(words_find("fdx", 2) == W_FORWARD); /* only the bytes given are looked at */
    CHECK(FIND("move_turtle") == W_NONE);     /* a C-like name is not classic Logo */
}

static void test_c_like_names(void) {
    CHECK(FIND_C("move_turtle") == W_FORWARD && FIND_C("forward") == W_FORWARD && FIND_C("fd") == W_FORWARD);
    CHECK(FIND_C("turn_right") == W_RIGHT && FIND_C("turn_left") == W_LEFT && FIND_C("move_back") == W_BACK);
    CHECK(FIND_C("pen_up") == W_PENUP && FIND_C("go_home") == W_HOME && FIND_C("clear_screen") == W_CLEARSCREEN);
    CHECK(FIND_C("set_pen_color") == W_SETPENCOLOR && FIND_C("set_position") == W_SETXY && FIND_C("random") == W_RANDOM);
    CHECK(FIND_C("repeat") == W_NONE && FIND_C("to") == W_NONE && FIND_C("make") == W_NONE); /* the classic forms are not functions */
    CHECK(FIND_C("") == W_NONE && FIND_C("move") == W_NONE);
}

static void test_every_word_is_whole(void) {
    for (uint32_t w = W_NONE + 1u; w < W_COUNT; w++) {
        const struct logo_word_info *info = words_info((enum logo_word)w);
        CHECK(info != NULL && info->help != NULL && info->example != NULL);
        CHECK(info->name != NULL || info->c_name != NULL);
        CHECK(info->c_name == NULL || info->c_example != NULL);
        CHECK(info->name == NULL || FIND(info->name) == (enum logo_word)w);
        CHECK(strlen(info->help) <= 32u); /* one line of the help page */
    }
    CHECK(words_info(W_NONE) == NULL && words_info(W_COUNT) == NULL);
}

static void test_colours(void) {
    CHECK(words_colour("red", 3) == 4 && words_colour("RED", 3) == 4 && words_colour("black", 5) == 0);
    CHECK(words_colour("grey", 4) == 15 && words_colour("gray", 4) == 15);
    CHECK(words_colour("redd", 4) == -1 && words_colour("", 0) == -1);
    CHECK(words_palette(7) == 0xffffffu && words_palette(16) == 0u && words_palette(9999) == 0u);
    CHECK(strcmp(words_colour_name(4), "red") == 0 && words_colour_name(16) == NULL);
}

int main(void) {
    RUN(test_long_and_short_names);
    RUN(test_any_case);
    RUN(test_unknown_names);
    RUN(test_c_like_names);
    RUN(test_every_word_is_whole);
    RUN(test_colours);
    return check_failures != 0;
}
