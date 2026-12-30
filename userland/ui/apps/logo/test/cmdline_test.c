/* cmdline: a line typed and edited, taken to be run, and brought back with Up and Down. */
#include "cmdline.h"

#include <string.h>

#include "check.h"
#include "keys.h"

static struct cmdline line;

static void type(const char *text) {
    for (; *text != '\0'; text++) {
        (void)cmdline_key(&line, (uint32_t)(unsigned char)*text);
    }
}

static void enter(const char *text) {
    char out[CMDLINE_BYTES];
    type(text);
    CHECK(cmdline_key(&line, KEY_RETURN) == CMDLINE_ENTERED);
    cmdline_take(&line, out);
    CHECK(strcmp(out, text) == 0);
}

static void test_typing_and_editing(void) {
    memset(&line, 0, sizeof line);
    type("fd 10");
    CHECK(strcmp(line.text, "fd 10") == 0 && line.caret == 5);
    CHECK(cmdline_key(&line, KEY_LEFT) == CMDLINE_MOVED && cmdline_key(&line, KEY_BACKSPACE) == CMDLINE_CHANGED);
    CHECK(strcmp(line.text, "fd 0") == 0);
    CHECK(cmdline_key(&line, KEY_HOME) == CMDLINE_MOVED && cmdline_key(&line, KEY_DELETE) == CMDLINE_CHANGED);
    CHECK(strcmp(line.text, "d 0") == 0 && cmdline_key(&line, KEY_END) == CMDLINE_MOVED && line.caret == 3);
    CHECK(cmdline_key(&line, KEY_DELETE) == CMDLINE_AS_IT_WAS && cmdline_key(&line, KEY_RIGHT) == CMDLINE_AS_IT_WAS);
}

static void test_return_on_an_empty_line_does_nothing(void) {
    memset(&line, 0, sizeof line);
    CHECK(cmdline_key(&line, KEY_RETURN) == CMDLINE_AS_IT_WAS && cmdline_key(&line, KEY_BACKSPACE) == CMDLINE_AS_IT_WAS);
}

static void test_history(void) {
    memset(&line, 0, sizeof line);
    enter("fd 10"), enter("rt 90"), enter("rt 90"); /* the same twice: kept once */
    CHECK(line.pasts == 2 && line.n == 0);
    type("dra");
    CHECK(cmdline_key(&line, KEY_UP) == CMDLINE_CHANGED && strcmp(line.text, "rt 90") == 0);
    CHECK(cmdline_key(&line, KEY_UP) == CMDLINE_CHANGED && strcmp(line.text, "fd 10") == 0);
    CHECK(cmdline_key(&line, KEY_UP) == CMDLINE_AS_IT_WAS); /* no older */
    CHECK(cmdline_key(&line, KEY_DOWN) == CMDLINE_CHANGED && cmdline_key(&line, KEY_DOWN) == CMDLINE_CHANGED);
    CHECK(strcmp(line.text, "dra") == 0);                     /* what was being typed is back */
    CHECK(cmdline_key(&line, KEY_DOWN) == CMDLINE_AS_IT_WAS);
}

static void test_the_history_is_bounded(void) {
    char text[8] = "fd 0";
    memset(&line, 0, sizeof line);
    for (uint32_t i = 0; i < CMDLINE_PAST + 5u; i++) {
        text[3] = (char)('a' + i % 26u);
        enter(text);
    }
    CHECK(line.pasts == CMDLINE_PAST && strcmp(line.past[0], "fd f") == 0);
}

static void test_a_full_line_takes_no_more(void) {
    memset(&line, 0, sizeof line);
    for (uint32_t i = 0; i < CMDLINE_BYTES + 20u; i++) {
        (void)cmdline_key(&line, 'x');
    }
    CHECK(line.n == CMDLINE_BYTES - 1u && line.text[line.n] == '\0');
    CHECK(cmdline_key(&line, 0x010003b1u) == CMDLINE_AS_IT_WAS); /* a two-byte character does not fit either */
}

static void test_set_cuts_at_control_characters(void) {
    memset(&line, 0, sizeof line);
    cmdline_set(&line, "fd 10\nrm -rf");
    CHECK(strcmp(line.text, "fd 10") == 0 && line.caret == 5);
}

int main(void) {
    RUN(test_typing_and_editing);
    RUN(test_return_on_an_empty_line_does_nothing);
    RUN(test_history);
    RUN(test_the_history_is_bounded);
    RUN(test_a_full_line_takes_no_more);
    RUN(test_set_cuts_at_control_characters);
    return check_failures != 0;
}
