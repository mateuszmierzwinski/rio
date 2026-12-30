/* shotargs: the two forms of the command line, what is refused, and the words to start again with. */
#include "shotargs.h"

#include <string.h>

#include "check.h"

#define ARGC(v) ((int)(sizeof(v) / sizeof((v)[0])))

static void test_modes(void) {
    enum shot_mode mode = SHOT_SCREEN;
    CHECK(shot_mode_parse("region", &mode) && mode == SHOT_REGION);
    CHECK(shot_mode_parse("window", &mode) && mode == SHOT_WINDOW);
    CHECK(shot_mode_parse("screen", &mode) && mode == SHOT_SCREEN);
    mode = SHOT_WINDOW;
    CHECK(!shot_mode_parse("Screen", &mode) && mode == SHOT_WINDOW);
    CHECK(!shot_mode_parse("", &mode) && !shot_mode_parse(NULL, &mode));
    CHECK(strcmp(shot_mode_word(SHOT_REGION), "region") == 0);
    CHECK(strcmp(shot_mode_word((enum shot_mode)99), "screen") == 0);
}

static void test_delays(void) {
    int32_t seconds = -1;
    CHECK(shot_delay_parse("0", &seconds) && seconds == 0);
    CHECK(shot_delay_parse("05", &seconds) && seconds == 5);
    CHECK(shot_delay_parse("60", &seconds) && seconds == 60);
    seconds = 7;
    CHECK(!shot_delay_parse("61", &seconds) && seconds == 7);
    CHECK(!shot_delay_parse("-1", &seconds) && !shot_delay_parse("", &seconds) && !shot_delay_parse(NULL, &seconds));
    CHECK(!shot_delay_parse("3s", &seconds) && !shot_delay_parse(" 3", &seconds) && !shot_delay_parse("003", &seconds));
    CHECK(!shot_delay_parse("1e1", &seconds) && !shot_delay_parse("+5", &seconds) && seconds == 7);
}

static void test_command_lines(void) {
    char *plain[] = {"rio-shot"};
    char *full[] = {"rio-shot", "-take", "region", "-delay", "5", "-show"};
    char *turned[] = {"rio-shot", "-show", "-delay", "10", "-take", "window"};
    struct shot_args args = {true, SHOT_WINDOW, 9, true};
    CHECK(shot_args_parse(ARGC(plain), plain, &args) && !args.take && !args.show && args.delay == 0);
    CHECK(shot_args_parse(ARGC(full), full, &args) && args.take && args.mode == SHOT_REGION && args.delay == 5 && args.show);
    CHECK(shot_args_parse(ARGC(turned), turned, &args) && args.mode == SHOT_WINDOW && args.delay == 10 && args.show);
    CHECK(shot_args_parse(0, plain, &args) && !args.take);
}

static void test_refused_command_lines(void) {
    char *no_mode[] = {"rio-shot", "-take"};
    char *bad_mode[] = {"rio-shot", "-take", "desktop"};
    char *bad_delay[] = {"rio-shot", "-take", "screen", "-delay", "61"};
    char *no_delay[] = {"rio-shot", "-take", "screen", "-delay"};
    char *alone[] = {"rio-shot", "-delay", "3"};
    char *show_alone[] = {"rio-shot", "-show"};
    char *stray[] = {"rio-shot", "picture.png"};
    char *holed[] = {"rio-shot", NULL};
    struct shot_args args = {true, SHOT_WINDOW, 9, true};
    CHECK(!shot_args_parse(ARGC(no_mode), no_mode, &args) && !shot_args_parse(ARGC(bad_mode), bad_mode, &args));
    CHECK(!shot_args_parse(ARGC(bad_delay), bad_delay, &args) && !shot_args_parse(ARGC(no_delay), no_delay, &args));
    CHECK(!shot_args_parse(ARGC(alone), alone, &args) && !shot_args_parse(ARGC(show_alone), show_alone, &args));
    CHECK(!shot_args_parse(ARGC(stray), stray, &args) && !shot_args_parse(ARGC(holed), holed, &args));
    CHECK(args.take && args.mode == SHOT_WINDOW && args.delay == 9 && args.show); /* left alone by every refusal */
}

static void test_the_words_to_start_again(void) {
    struct shot_args args = {true, SHOT_WINDOW, 10, false}, back;
    char delay[SHOT_DELAY_TEXT];
    const char *argv[SHOT_ARGV];
    CHECK(shot_command(&args, "/usr/bin/rio-shot", delay, argv));
    CHECK(strcmp(argv[1], "-take") == 0 && strcmp(argv[2], "window") == 0 && strcmp(argv[4], "10") == 0 && argv[6] == NULL);
    CHECK(shot_args_parse(SHOT_ARGV - 1, (char *const *)argv, &back) && back.mode == SHOT_WINDOW && back.delay == 10 && back.show);
    args.delay = 61;
    CHECK(!shot_command(&args, "x", delay, argv));
    args.delay = -1;
    CHECK(!shot_command(&args, "x", delay, argv));
}

int main(void) {
    RUN(test_modes);
    RUN(test_delays);
    RUN(test_command_lines);
    RUN(test_refused_command_lines);
    RUN(test_the_words_to_start_again);
    return check_failures != 0;
}
