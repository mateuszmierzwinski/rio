/* shotkeys_test — which keys start the screenshot tool, and the list of windows it is given. */
#include <string.h>

#include "check.h"
#include "shotkeys.h"

static void test_the_mac_keys_with_the_windows_key(void) {
    CHECK(shotkeys_action('3', true, true) == SHOT_SCREEN && shotkeys_action('#', true, true) == SHOT_SCREEN);
    CHECK(shotkeys_action('4', true, true) == SHOT_REGION && shotkeys_action('$', true, true) == SHOT_REGION);
    CHECK(shotkeys_action('5', true, true) == SHOT_OPEN && shotkeys_action('%', true, true) == SHOT_OPEN);
    CHECK(shotkeys_action(SHOT_KEY_PRINT, false, false) == SHOT_OPEN && shotkeys_action(SHOT_KEY_PRINT, false, true) == SHOT_OPEN);
}

static void test_keys_that_are_not_for_it(void) {
    CHECK(shotkeys_action('3', true, false) == SHOT_NOTHING); /* no Shift */
    CHECK(shotkeys_action('3', false, true) == SHOT_NOTHING); /* a '#' being typed */
    CHECK(shotkeys_action('4', false, false) == SHOT_NOTHING);
    CHECK(shotkeys_action('6', true, true) == SHOT_NOTHING && shotkeys_action('a', true, true) == SHOT_NOTHING);
    CHECK(shotkeys_action(SHOT_KEY_PRINT, true, false) == SHOT_NOTHING);
    CHECK(shotkeys_entry(SHOT_NOTHING) == NULL && shotkeys_entry((enum shot_action)99) == NULL);
}

static void test_how_the_tool_is_started(void) {
    const struct launch_entry *e = shotkeys_entry(SHOT_REGION);
    CHECK(e != NULL && strcmp(e->argv[0], SHOT_TOOL) == 0 && strcmp(e->argv[1], "-take") == 0);
    CHECK(strcmp(e->argv[2], "region") == 0 && e->argv[3] == NULL);
    CHECK(strcmp(shotkeys_entry(SHOT_SCREEN)->argv[2], "screen") == 0);
    CHECK(shotkeys_entry(SHOT_OPEN)->argv[1] == NULL);
}

/* A scene of four: a tabbed window under a GTK one, a hidden one, and a sheet without a tab on top. */
static void four_windows(struct scene *s) {
    memset(s, 0, sizeof *s);
    s->window[0] = (struct window){.id = 1, .at = {100, 80, 400, 300}, .tab = {.width = 120, .height = 24}};
    s->window[1] = (struct window){.id = 2, .at = {-30, 500, 600, 400}, .bare = true, .inner = {20, 20, 560, 360}};
    s->window[2] = (struct window){.id = 3, .at = {0, 0, 50, 50}, .tab = {.width = 40, .height = 24}, .hidden = true};
    s->window[3] = (struct window){.id = 4, .at = {900, 400, 200, 100}};
    s->order[0] = 0, s->order[1] = 1, s->order[2] = 2, s->order[3] = 3;
    s->windows = 4;
}

static void test_the_list_is_the_programs_windows_topmost_first(void) {
    static struct scene s;
    char out[128];
    four_windows(&s);
    CHECK(shotkeys_list_windows(&s, out, sizeof out) == strlen(out));
    CHECK(strcmp(out, "-10 520 560 360\n100 80 400 300\n") == 0);
    s.window[1].inner = (struct canvas_rect){0, 0, 0, 0}; /* it did not say where its window is: all of it */
    (void)shotkeys_list_windows(&s, out, sizeof out);
    CHECK(strncmp(out, "-30 500 600 400\n", 16) == 0);
}

static void test_a_list_that_does_not_fit(void) {
    static struct scene s;
    char out[20];
    four_windows(&s);
    CHECK(shotkeys_list_windows(&s, out, sizeof out) == 16 && strcmp(out, "-10 520 560 360\n") == 0); /* whole lines only */
    CHECK(shotkeys_list_windows(&s, out, 5) == 0 && out[0] == '\0');
    out[0] = 'x';
    CHECK(shotkeys_list_windows(&s, out, 0) == 0 && out[0] == 'x'); /* no room: nothing touched */
    s.windows = 0;
    CHECK(shotkeys_list_windows(&s, out, sizeof out) == 0 && out[0] == '\0');
}

int main(void) {
    RUN(test_the_mac_keys_with_the_windows_key);
    RUN(test_keys_that_are_not_for_it);
    RUN(test_how_the_tool_is_started);
    RUN(test_the_list_is_the_programs_windows_topmost_first);
    RUN(test_a_list_that_does_not_fit);
    return check_failures != 0;
}
