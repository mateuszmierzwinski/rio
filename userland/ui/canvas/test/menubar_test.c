/* menubar: where the titles and the sheet lie, what a pointer does, and that it draws. */
#include "menubar.h"

#include <string.h>

#include "check.h"

static const struct menubar_menu menus[] = {
    {"File", {"New", "Open...", "Save"}, 3},
    {"Playback", {"Play", "Stop"}, 2},
};

static struct menubar fresh(void) {
    return (struct menubar){.menu = menus, .menus = 2, .x = 10, .top = 24, .width = 400, .open = MENUBAR_NOTHING, .lit = MENUBAR_NOTHING};
}

static void test_places(void) {
    struct menubar m = fresh();
    struct canvas_rect file = menubar_title_box(&m, NULL, 0), play = menubar_title_box(&m, NULL, 1), sheet;
    CHECK(file.x == 14 && file.y == 24 && file.w == 4 * 8 + 20 && file.h == MENUBAR_H);
    CHECK(play.x == file.x + file.w && play.w == 8 * 8 + 20 && menubar_title_box(&m, NULL, 2).w == 0);
    CHECK(menubar_sheet_box(&m, NULL).w == 0); /* none open */
    m.open = 1;
    sheet = menubar_sheet_box(&m, NULL);
    CHECK(sheet.x == play.x && sheet.y == 24 + MENUBAR_H && sheet.h == 2 * MENUBAR_ROW + 12 && sheet.w >= 150);
    m.open = 7;
    CHECK(menubar_sheet_box(&m, NULL).w == 0);
}

static void test_the_pointer(void) {
    struct menubar m = fresh();
    bool changed = false, taken = false;
    CHECK(menubar_pointer(&m, NULL, 20, 30, false, &changed, &taken) == MENUBAR_NOTHING && !changed && !taken && m.open == MENUBAR_NOTHING);
    CHECK(menubar_pointer(&m, NULL, 20, 30, true, &changed, &taken) == MENUBAR_NOTHING && changed && taken && m.open == 0);
    CHECK(menubar_pointer(&m, NULL, 30, 24 + MENUBAR_H + 6 + MENUBAR_ROW + 3, false, &changed, &taken) == MENUBAR_NOTHING && changed && m.lit == 1);
    CHECK(menubar_pointer(&m, NULL, 80, 30, false, &changed, &taken) == MENUBAR_NOTHING && changed && m.open == 1 && m.lit == MENUBAR_NOTHING); /* along the titles */
    CHECK(menubar_pointer(&m, NULL, 20, 30, false, &changed, &taken) == MENUBAR_NOTHING && m.open == 0);
    CHECK(menubar_pointer(&m, NULL, 30, 24 + MENUBAR_H + 6 + 2 * MENUBAR_ROW + 3, true, &changed, &taken) == MENUBAR_CHOICE(0, 2));
    CHECK(changed && taken && m.open == MENUBAR_NOTHING && m.lit == MENUBAR_NOTHING);
    (void)menubar_pointer(&m, NULL, 80, 30, true, &changed, &taken);
    CHECK(m.open == 1);
    CHECK(menubar_pointer(&m, NULL, 300, 300, true, &changed, &taken) == MENUBAR_NOTHING && taken && m.open == MENUBAR_NOTHING); /* a press elsewhere closes, and is not the window's */
    CHECK(menubar_pointer(&m, NULL, 300, 300, true, &changed, &taken) == MENUBAR_NOTHING && !taken && !changed); /* the next one is */
    (void)menubar_pointer(&m, NULL, 80, 30, true, &changed, &taken);
    CHECK(menubar_pointer(&m, NULL, 80, 30, true, &changed, &taken) == MENUBAR_NOTHING && m.open == MENUBAR_NOTHING); /* its own title closes it */
    (void)menubar_pointer(&m, NULL, 80, 30, true, &changed, &taken);
    CHECK(menubar_pointer(&m, NULL, 90, 24 + MENUBAR_H + 6 + 2 * MENUBAR_ROW + 3, true, &changed, &taken) == MENUBAR_NOTHING); /* under its two items: no third */
}

static void test_it_draws(void) {
    static uint32_t px[420 * 200];
    struct canvas c = {px, 420, 200, 420};
    struct menubar m = fresh();
    memset(px, 0xff, sizeof px);
    menubar_draw(&c, NULL, &m);
    CHECK(px[30 * 420 + 200] == 0 && px[60 * 420 + 30] == 0xffffffffu); /* the bar is the window's glass; nothing under it is touched */
    m.open = 0, m.lit = 1;
    menubar_draw(&c, NULL, &m);
    CHECK(px[(24 + MENUBAR_H + 6 + MENUBAR_ROW + 10) * 420 + 60] != px[(24 + MENUBAR_H + 6 + 10) * 420 + 60]); /* the lit row is picked out */
    CHECK(px[180 * 420 + 300] == 0xffffffffu);
}

int main(void) {
    test_places();
    test_the_pointer();
    test_it_draws();
    return check_failures == 0 ? 0 : 1;
}
