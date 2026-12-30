/* layout_test — where rio-vlc's parts stand: in the film's own window, in one the desktop sized, in full screen. */
#include "layout.h"

#include "controls.h"
#include "check.h"

static void test_the_films_own_window(void) {
    struct canvas_rect film = {0, 0, 960, 540}, content = layout_content(film);
    struct layout l = layout_of(content.w, content.h, film, false);
    CHECK(content.w == 960 + 24 && content.h == 28 + 540 + CONTROLS_BAR);
    CHECK(l.picture.x == 12 && l.picture.y == 28 && l.picture.w == 960 && l.picture.h == 540); /* the picture at its size */
    CHECK(l.bar_top == 28 + 540 && l.chrome);
}

static void test_a_narrow_film_keeps_room_for_the_bar(void) {
    struct canvas_rect film = {0, 0, 302, 540}, content = layout_content(film);
    struct layout l = layout_of(content.w, content.h, film, false);
    CHECK(content.w == LAYOUT_LEAST_W + 24);                    /* never narrower: the menu's titles and the bar need it */
    CHECK(l.picture.w == 302 && l.picture.h == 540);
    CHECK(l.picture.x == 12 + (480 - 302) / 2 && l.picture.y == 28); /* in the middle */
    content = layout_content((struct canvas_rect){0, 0, 0, 0});
    CHECK(content.w == LAYOUT_LEAST_W + 24 && content.h == 28 + 2 + CONTROLS_BAR); /* a film with no size: still a window */
}

static void test_full_screen(void) {
    struct canvas_rect film = {0, 0, 960, 540};
    struct layout l = layout_of(1280, 720, film, true);
    CHECK(l.picture.x == 0 && l.picture.y == 0 && l.picture.w == 1280 && l.picture.h == 720 && !l.chrome);
    CHECK(l.bar_top == 720 - CONTROLS_BAR); /* the bar lies over the picture's last rows */
    l = layout_of(1280, 720, (struct canvas_rect){0, 0, 720, 540}, true);
    CHECK(l.picture.w == 960 && l.picture.h == 720 && l.picture.x == 160 && l.picture.y == 0); /* black left and right */
    l = layout_of(1280, 720, (struct canvas_rect){0, 0, 960, 400}, true);
    CHECK(l.picture.w == 1280 && l.picture.h == 532 && l.picture.x == 0 && l.picture.y == 94); /* black above and below */
}

static void test_a_window_the_desktop_sized(void) {
    struct layout l = layout_of(1280, 690, (struct canvas_rect){0, 0, 960, 540}, false);
    CHECK(l.chrome && l.bar_top == 690 - CONTROLS_BAR);
    CHECK(l.picture.h == 690 - 28 - CONTROLS_BAR && l.picture.y == 28);     /* the height binds: 598 rows */
    CHECK(l.picture.w == 1062 && l.picture.x == 12 + (1256 - 1062) / 2);    /* 960 * 598 / 540, even */
    l = layout_of(10, 10, (struct canvas_rect){0, 0, 960, 540}, false);
    CHECK(l.picture.w >= 2 && l.picture.h >= 2); /* a window too small for its parts: still a picture, never a size below 2 */
}

static void test_where_a_panel_stands(void) {
    struct layout l = layout_of(504, 28 + 252 + CONTROLS_BAR, (struct canvas_rect){0, 0, 480, 252}, false);
    struct canvas_rect at = layout_panel(504, &l, 468, 236);
    CHECK(at.x == 18 && at.y == 28 + 8 && at.w == 468 && at.h == 236); /* in the smallest window: whole, above the bar */
    CHECK(at.y + at.h <= l.bar_top);
    at = layout_panel(300, &l, 468, 236);
    CHECK(at.x == 0); /* wider than the window: from its left edge, never left of it */
    l = layout_of(1280, 720, (struct canvas_rect){0, 0, 960, 540}, true);
    at = layout_panel(1280, &l, 340, 156);
    CHECK(at.x == 470 && at.y == (720 - CONTROLS_BAR - 156) / 2); /* full screen: no menu bar above it */
    l.bar_top = 100;
    CHECK(layout_panel(1280, &l, 340, 156).y == 0); /* no room above the bar: from the top */
}

int main(void) {
    test_the_films_own_window();
    test_a_narrow_film_keeps_room_for_the_bar();
    test_full_screen();
    test_a_window_the_desktop_sized();
    test_where_a_panel_stands();
    return failures != 0;
}
