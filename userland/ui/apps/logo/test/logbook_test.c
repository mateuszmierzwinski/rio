/* logbook: the last lines kept, the older ones forgotten, long ones cut. */
#include "logbook.h"

#include <stdio.h>
#include <string.h>

#include "check.h"

static struct logbook log_;

static void test_lines_newest_first(void) {
    memset(&log_, 0, sizeof log_);
    logbook_add(&log_, LOGBOOK_RAN, "fd 100");
    logbook_add(&log_, LOGBOOK_PRINTED, "5");
    CHECK(log_.count == 2 && strcmp(logbook_recent(&log_, 0)->text, "5") == 0);
    CHECK(strcmp(logbook_recent(&log_, 1)->text, "fd 100") == 0 && logbook_recent(&log_, 1)->kind == LOGBOOK_RAN);
    CHECK(logbook_recent(&log_, 2) == NULL);
}

static void test_a_text_of_several_lines(void) {
    memset(&log_, 0, sizeof log_);
    logbook_add(&log_, LOGBOOK_PRINTED, "1\n2\n3\n");
    CHECK(log_.count == 3 && strcmp(logbook_recent(&log_, 0)->text, "3") == 0 && strcmp(logbook_recent(&log_, 2)->text, "1") == 0);
    logbook_add(&log_, LOGBOOK_NOTE, "");
    CHECK(log_.count == 3); /* nothing: no line */
}

static void test_the_oldest_are_forgotten(void) {
    char text[16];
    memset(&log_, 0, sizeof log_);
    for (uint32_t i = 0; i < LOGBOOK_LINES + 10u; i++) {
        snprintf(text, sizeof text, "line %u", (unsigned)i);
        logbook_add(&log_, LOGBOOK_NOTE, text);
    }
    CHECK(log_.count == LOGBOOK_LINES && log_.added == LOGBOOK_LINES + 10u);
    CHECK(strcmp(logbook_recent(&log_, 0)->text, "line 73") == 0);
    CHECK(strcmp(logbook_recent(&log_, LOGBOOK_LINES - 1u)->text, "line 10") == 0);
    CHECK(logbook_recent(&log_, LOGBOOK_LINES) == NULL);
}

static void test_a_long_line_is_cut_between_characters(void) {
    char text[LOGBOOK_BYTES * 2u];
    memset(&log_, 0, sizeof log_);
    memset(text, 'x', sizeof text - 1u);
    text[sizeof text - 1u] = '\0';
    memcpy(text + LOGBOOK_BYTES - 2u, "\u03b1", 2); /* a two-byte character astride the cut */
    logbook_add(&log_, LOGBOOK_ERROR, text);
    CHECK(strlen(logbook_recent(&log_, 0)->text) == LOGBOOK_BYTES - 2u);
}

static void test_clear(void) {
    memset(&log_, 0, sizeof log_);
    logbook_add(&log_, LOGBOOK_NOTE, "a");
    logbook_clear(&log_);
    CHECK(log_.count == 0 && logbook_recent(&log_, 0) == NULL && log_.added == 2);
}

int main(void) {
    RUN(test_lines_newest_first);
    RUN(test_a_text_of_several_lines);
    RUN(test_the_oldest_are_forgotten);
    RUN(test_a_long_line_is_cut_between_characters);
    RUN(test_clear);
    return check_failures != 0;
}
