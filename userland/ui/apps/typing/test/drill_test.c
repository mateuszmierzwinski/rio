/* drill: right keys move on, wrong keys stay and are counted, time runs from the first key to the last. */
#include "drill.h"

#include <string.h>

#include "check.h"

static struct drill d;
static struct tally t;

static void begin(const char *text) {
    memset(&t, 0, sizeof t);
    drill_begin(&d, text);
}

static void test_typing_a_text_right(void) {
    begin("fj f");
    CHECK(drill_wanted(&d) == 'f' && !drill_is_done(&d));
    CHECK(drill_type(&d, &t, 'f', 1000) == DRILL_RIGHT && drill_type(&d, &t, 'j', 1200) == DRILL_RIGHT);
    CHECK(drill_type(&d, &t, ' ', 1500) == DRILL_RIGHT && drill_type(&d, &t, 'f', 2000) == DRILL_FINISHED);
    CHECK(t.hits == 4 && t.misses == 0 && t.ms == 1000 && t.struck['f'] == 2 && t.struck[' '] == 1);
    CHECK(drill_is_done(&d) && drill_wanted(&d) == 0 && drill_type(&d, &t, 'f', 2500) == DRILL_IGNORED && t.hits == 4);
}

static void test_a_wrong_key_does_not_move_on(void) {
    begin("ab");
    CHECK(drill_type(&d, &t, 'x', 100) == DRILL_WRONG && drill_type(&d, &t, 'A', 200) == DRILL_WRONG);
    CHECK(d.at == 0 && t.misses == 2 && t.missed['a'] == 2 && t.hits == 0 && d.slipped[0] == 1);
    CHECK(drill_type(&d, &t, 'a', 300) == DRILL_RIGHT && d.at == 1 && d.slipped[1] == 0 && t.ms == 200);
}

static void test_what_is_no_key_is_ignored(void) {
    begin("a");
    CHECK(drill_type(&d, &t, '\0', 100) == DRILL_IGNORED && drill_type(&d, &t, '\n', 100) == DRILL_IGNORED);
    CHECK(drill_type(&d, &t, (char)0x7f, 100) == DRILL_IGNORED && t.hits == 0 && t.misses == 0 && !d.running);
}

static void test_the_clock(void) {
    begin("abc");
    CHECK(drill_live_ms(&d, &t, 5000) == 0); /* not started: no time runs */
    (void)drill_type(&d, &t, 'a', 5000);
    CHECK(drill_live_ms(&d, &t, 5400) == 400);
    (void)drill_type(&d, &t, 'b', 60000); /* a long wait counts as its most */
    CHECK(t.ms == DRILL_GAP_MOST_MS);
    drill_resume(&d, 90000); /* after a pause */
    (void)drill_type(&d, &t, 'c', 90300);
    CHECK(t.ms == DRILL_GAP_MOST_MS + 300 && drill_live_ms(&d, &t, 99999) == t.ms);
}

static void test_a_clock_that_runs_backwards(void) {
    begin("ab");
    (void)drill_type(&d, &t, 'a', 5000);
    (void)drill_type(&d, &t, 'b', 4000);
    CHECK(t.ms == 0 && drill_live_ms(&d, &t, -100) == 0);
}

static void test_texts_are_cut_to_what_can_be_typed(void) {
    static char longer[DRILL_TEXT_MAX * 2u];
    memset(longer, 'a', sizeof longer - 1u);
    begin(longer);
    CHECK(d.length == DRILL_TEXT_MAX - 1u && d.text[d.length] == '\0');
    begin("ab\ncd");
    CHECK(d.length == 2);
    begin(NULL);
    CHECK(d.length == 0 && drill_is_done(&d) && drill_type(&d, &t, 'a', 0) == DRILL_IGNORED);
}

static void test_counts_stop_at_their_most(void) {
    begin("aa");
    t.hits = DRILL_COUNT_MOST, t.misses = DRILL_COUNT_MOST, t.missed['a'] = DRILL_COUNT_MOST;
    (void)drill_type(&d, &t, 'x', 0);
    (void)drill_type(&d, &t, 'a', 0);
    CHECK(t.hits == DRILL_COUNT_MOST && t.misses == DRILL_COUNT_MOST && t.missed['a'] == DRILL_COUNT_MOST);
}

int main(void) {
    RUN(test_typing_a_text_right);
    RUN(test_a_wrong_key_does_not_move_on);
    RUN(test_what_is_no_key_is_ignored);
    RUN(test_the_clock);
    RUN(test_a_clock_that_runs_backwards);
    RUN(test_texts_are_cut_to_what_can_be_typed);
    RUN(test_counts_stop_at_their_most);
    return check_failures != 0;
}
