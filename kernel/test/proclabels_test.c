#include "core/proclabels.h"

#include <string.h>

#include "ktest.h"

static void test_no_access_no_labels(void) {
    struct proclabel_facts f = {0};
    KTEST_CHECK(proclabels_of(&f) == 0u);
    KTEST_CHECK(!proclabels_pause_on_unplug(0u));
}

static void test_writing_makes_display_alone(void) {
    struct proclabel_facts f = {.display_written = true, .display_read = true};
    KTEST_CHECK(proclabels_of(&f) == PROCLABEL_DISPLAY);
    KTEST_CHECK(proclabels_pause_on_unplug(PROCLABEL_DISPLAY));
}

/* vncd: the framebuffer read only, and a listening socket. Never paused. */
static void test_vnc_is_a_reader_and_listener_and_never_pauses(void) {
    struct proclabel_facts f = {.display_read = true, .listening = true};
    uint32_t labels = proclabels_of(&f);
    KTEST_CHECK(labels == (PROCLABEL_DISPLAY_READER | PROCLABEL_LISTENER));
    KTEST_CHECK(!proclabels_pause_on_unplug(labels));
}

static void test_the_desktop_mark_pauses(void) {
    struct proclabel_facts f = {.desktop = true};
    KTEST_CHECK(proclabels_of(&f) == PROCLABEL_DESKTOP);
    KTEST_CHECK(proclabels_pause_on_unplug(PROCLABEL_DESKTOP));
    KTEST_CHECK(!proclabels_pause_on_unplug(PROCLABEL_LISTENER));
}

static void test_format_says_each_label_in_order(void) {
    char out[64];
    uint32_t n = proclabels_format(PROCLABEL_DESKTOP | PROCLABEL_DISPLAY_READER | PROCLABEL_LISTENER, out,
                                   sizeof out);
    KTEST_CHECK(n == strlen("display-reader\nlistener\ndesktop\n"));
    KTEST_CHECK(memcmp(out, "display-reader\nlistener\ndesktop\n", n) == 0);
    KTEST_CHECK(proclabels_format(0u, out, sizeof out) == 0u);
}

/* A line that does not fit is left out whole, and nothing is written past room. */
static void test_format_never_overruns(void) {
    char out[12];
    memset(out, 'x', sizeof out);
    uint32_t n = proclabels_format(PROCLABEL_DISPLAY | PROCLABEL_LISTENER, out, 10u);
    KTEST_CHECK(n == 8u);
    KTEST_CHECK(memcmp(out, "display\n", 8u) == 0);
    KTEST_CHECK(out[10] == 'x' && out[11] == 'x');
    KTEST_CHECK(proclabels_format(PROCLABEL_DISPLAY, out, 0u) == 0u);
}

static void test_the_mark_is_set_and_taken_away(void) {
    bool desktop = false;
    KTEST_CHECK(proclabels_parse_mark("desktop", 7u, &desktop) && desktop);
    KTEST_CHECK(proclabels_parse_mark("-desktop\n", 9u, &desktop) && !desktop);
    KTEST_CHECK(proclabels_parse_mark("desktop\n", 8u, &desktop) && desktop);
}

/* Labels read from access cannot be claimed; junk and near misses are refused
 * and leave the mark as it was. */
static void test_anything_else_is_refused(void) {
    bool desktop = true;
    const char *bad[] = {"", "display", "listener", "desk", "desktops", "-", "--desktop", "desktop\n\n", " desktop",
                         "Desktop", "desktop\0"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        uint32_t n = (uint32_t)strlen(bad[i]);
        KTEST_CHECK(!proclabels_parse_mark(bad[i], i == 10 ? 8u : n, &desktop));
    }
    KTEST_CHECK(desktop);
}

int main(void) {
    KTEST_RUN(test_no_access_no_labels);
    KTEST_RUN(test_writing_makes_display_alone);
    KTEST_RUN(test_vnc_is_a_reader_and_listener_and_never_pauses);
    KTEST_RUN(test_the_desktop_mark_pauses);
    KTEST_RUN(test_format_says_each_label_in_order);
    KTEST_RUN(test_format_never_overruns);
    KTEST_RUN(test_the_mark_is_set_and_taken_away);
    KTEST_RUN(test_anything_else_is_refused);
    return ktest_failures();
}
