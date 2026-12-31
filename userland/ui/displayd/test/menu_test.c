/* menu_test — the Menu's rows, its search, where the pointer and the keys take it. */
#include "check.h"
#include "menu.h"

#include <stdio.h>
#include <string.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u

static const struct canvas_rect tab = {0, 0, 88, 32};

static void type(struct menu *m, const char *text) {
    for (; *text != '\0'; text++) {
        (void)menu_key(m, (uint32_t)(unsigned char)*text);
    }
}

/* The sheet as it opens: the Menu's own programs, then the four submenus in their order. */
static void test_rows_are_programs_then_submenus(void) {
    struct menu m;
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n, own = 0;
    menu_reset(&m);
    (void)launch_menu(&own);
    n = menu_rows(&m, rows, MENU_ROWS_MAX);
    CHECK(n == own + LAUNCH_CATEGORIES && rows[0].entry != NULL && strcmp(rows[0].label, "Terminal") == 0);
    CHECK(rows[own].entry == NULL && strcmp(rows[own].label, "Accessories") == 0 && rows[own].category == LAUNCH_ACCESSORIES);
    CHECK(strcmp(rows[own + 1u].label, "Games") == 0 && strcmp(rows[own + 2u].label, "Graphics") == 0);
    CHECK(strcmp(rows[own + 3u].label, "Multimedia") == 0 && rows[own + 3u].category == LAUNCH_MULTIMEDIA);
    CHECK(strcmp(rows[own + 4u].label, "System") == 0);
    CHECK(menu_rows(&m, rows, 2) == 2); /* no more than there is room for */
    CHECK(strcmp(launch_category_name((enum launch_category)7), "") == 0 && launch_category((enum launch_category)-1, &n) == NULL && n == 0);
}

/* What is typed finds programs in every list, each once, whatever the letters' case. */
static void test_search_finds_programs_everywhere(void) {
    struct menu m;
    struct menu_row rows[MENU_ROWS_MAX];
    menu_reset(&m);
    type(&m, "te");
    CHECK(menu_rows(&m, rows, MENU_ROWS_MAX) == 4); /* Terminal (once, though it is in two lists), Notepad (noTEpad), Teapot, System Settings */
    CHECK(strcmp(rows[0].label, "Terminal") == 0 && strcmp(rows[1].label, "Notepad") == 0 && strcmp(rows[2].label, "Teapot") == 0);
    CHECK(m.lit == 0 && menu_chosen(&m) == rows[0].entry);
    type(&m, "APO");
    CHECK(menu_rows(&m, rows, MENU_ROWS_MAX) == 1 && strcmp(rows[0].label, "Teapot") == 0);
    CHECK(menu_key(&m, KEY_RETURN) == MENU_KEY_START && strcmp(menu_chosen(&m)->argv[0], "/usr/bin/rio-teapot") == 0);
    type(&m, "zzz");
    CHECK(menu_rows(&m, rows, MENU_ROWS_MAX) == 0 && menu_chosen(&m) == NULL && menu_key(&m, KEY_RETURN) == MENU_KEY_SPENT);
    for (int i = 0; i < 80; i++) {
        (void)menu_key(&m, 'a'); /* more than the field holds: cut, not overrun */
    }
    CHECK(strlen(m.search) == MENU_SEARCH_MAX - 1u);
}

/* Escape empties the field first and closes second; Backspace on an empty field does nothing. */
static void test_escape_and_backspace(void) {
    struct menu m;
    menu_reset(&m);
    CHECK(menu_key(&m, KEY_BACKSPACE) == MENU_KEY_SPENT);
    type(&m, "ge");
    CHECK(menu_key(&m, KEY_BACKSPACE) == MENU_KEY_CHANGED && strcmp(m.search, "g") == 0);
    CHECK(menu_key(&m, KEY_ESCAPE) == MENU_KEY_CHANGED && m.search[0] == '\0' && m.lit == -1);
    CHECK(menu_key(&m, KEY_ESCAPE) == MENU_KEY_CLOSE);
    CHECK(menu_key(&m, 0xffe1u) == MENU_KEY_NOT_OURS); /* a shift key: somebody else's */
}

/* The pointer on a submenu's row opens it beside the row; on a program's row it closes; a press starts a program only. */
static void test_pointer_opens_submenus_and_presses_start(void) {
    struct menu m;
    struct canvas_rect at, sub;
    uint32_t own = 0, count = 0;
    menu_reset(&m);
    (void)launch_menu(&own);
    at = menu_place(&m, tab, 720);
    CHECK(at.w == MENU_WIDTH && at.y == tab.y + tab.h + 6 && menu_sub_place(&m, at, 720).w == 0);
    CHECK(menu_point(&m, 100, 46 + 10) && m.lit == 0 && m.open == -1);
    CHECK(menu_pressed(&m, false) != NULL && strcmp(menu_pressed(&m, false)->label, "Terminal") == 0);
    CHECK(menu_point(&m, 100, at.h - 58 - 20 - ((int32_t)LAUNCH_CATEGORIES - 1) * 38) && m.lit == (int32_t)own && m.open == LAUNCH_ACCESSORIES);
    CHECK(menu_pressed(&m, false) == NULL); /* a submenu's row starts nothing */
    sub = menu_sub_place(&m, at, 720);
    (void)launch_category(LAUNCH_ACCESSORIES, &count);
    CHECK(sub.w == MENU_SUB_WIDTH && sub.x == at.x + at.w - 6 && sub.h == 12 + (int32_t)count * 38);
    CHECK(menu_point_sub(&m, 50, 6 + 3 * 38 + 5) && m.sub_lit == 3 && m.lit == (int32_t)own); /* Calculator, Notepad, Terminal, Files */
    CHECK(strcmp(menu_pressed(&m, true)->label, "Files") == 0 && menu_chosen(&m) == menu_pressed(&m, true));
    CHECK(menu_point_away(&m) && m.sub_lit == -1 && m.open == LAUNCH_ACCESSORIES && m.lit == (int32_t)own);
    CHECK(!menu_point_away(&m)); /* nothing changed: nothing to draw */
    CHECK(menu_point(&m, 100, 46 + 38 + 10) && m.open == -1 && m.lit == 1);
    CHECK(menu_point(&m, 10, 46 + 10) && m.lit == -1); /* the band is no row */
    CHECK(menu_point(&m, 28 + 10, at.h - 20) && m.power_lit == 0 && strcmp(menu_pressed(&m, false)->label, "Hibernate") == 0);
    CHECK(menu_point(&m, at.w - 10, at.h - 20) && m.power_lit == 2 && menu_point(&m, 100, 20) && m.power_lit == -1);
    CHECK(menu_pressed(&m, false) == NULL); /* the search field starts nothing */
}

/* A sheet near the screen's foot is moved up to stay on it. */
static void test_sheets_stay_on_the_screen(void) {
    struct menu m;
    struct canvas_rect at, sub;
    menu_reset(&m);
    at = menu_place(&m, (struct canvas_rect){0, 650, 88, 32}, 720);
    CHECK(at.y + at.h <= 720 - 8 && at.y >= 8);
    m.open = LAUNCH_SYSTEM;
    sub = menu_sub_place(&m, at, 720);
    CHECK(sub.y + sub.h <= 720 - 8 && sub.y >= 8);
    type(&m, "x"); /* typing closes the submenu and the sheet is as tall as what was found */
    CHECK(m.open == -1 && menu_place(&m, tab, 720).h < menu_place(&(struct menu){.open = -1}, tab, 720).h);
}

/* The keys: Down and Up go round the rows, Right or Return opens a submenu, Left closes it. */
static void test_keys_move_and_open(void) {
    struct menu m;
    uint32_t own = 0, count = 0;
    menu_reset(&m);
    (void)launch_menu(&own);
    (void)launch_category(LAUNCH_ACCESSORIES, &count);
    CHECK(menu_key(&m, KEY_UP) == MENU_KEY_CHANGED && m.lit == (int32_t)(own + LAUNCH_CATEGORIES) - 1);
    CHECK(menu_key(&m, KEY_DOWN) == MENU_KEY_CHANGED && m.lit == 0 && menu_key(&m, KEY_RIGHT) == MENU_KEY_SPENT);
    CHECK(menu_key(&m, KEY_RETURN) == MENU_KEY_START);
    for (uint32_t i = 0; i < own; i++) {
        (void)menu_key(&m, KEY_DOWN);
    }
    CHECK(m.lit == (int32_t)own && menu_key(&m, KEY_RETURN) == MENU_KEY_CHANGED && m.open == LAUNCH_ACCESSORIES && m.sub_lit == 0);
    CHECK(menu_key(&m, KEY_UP) == MENU_KEY_CHANGED && m.sub_lit == (int32_t)count - 1);
    CHECK(menu_key(&m, KEY_RETURN) == MENU_KEY_START && menu_chosen(&m)->argv[0] != NULL);
    CHECK(menu_key(&m, KEY_LEFT) == MENU_KEY_CHANGED && m.open == -1 && m.lit == (int32_t)own);
    CHECK(menu_key(&m, KEY_LEFT) == MENU_KEY_SPENT && menu_key(&m, KEY_RIGHT) == MENU_KEY_CHANGED && m.open == LAUNCH_ACCESSORIES);
    CHECK(menu_key(&m, KEY_ESCAPE) == MENU_KEY_CHANGED && m.open == -1);
}

/* The pictures are drawn without a font and without a row picked out, and change what they are drawn on. */
static void test_the_pictures_draw(void) {
    static uint32_t px[MENU_WIDTH * 400];
    struct canvas sheet = {px, MENU_WIDTH, 400, MENU_WIDTH};
    struct menu m;
    menu_reset(&m);
    menu_draw(&sheet, NULL, &m);
    CHECK((px[5] & 0xffu) > 200u && px[5] >> 24 == 0xffu); /* the band: blue, opaque */
    CHECK(px[200 * MENU_WIDTH + 100] != px[5]);
    m.open = LAUNCH_GRAPHICS, m.sub_lit = 0;
    memset(px, 0, sizeof px);
    sheet.width = sheet.stride = MENU_SUB_WIDTH, sheet.height = 88;
    menu_sub_draw(&sheet, NULL, &m);
    CHECK(px[20 * MENU_SUB_WIDTH + 100] != px[60 * MENU_SUB_WIDTH + 100]); /* the first row is picked out, the second not */
}

static struct launch_shortcut in_folder(const char *folder, const char *text, const char *file) {
    struct launch_shortcut s;
    memset(&s, 0, sizeof s);
    snprintf(s.folder, sizeof s.folder, "%s", folder);
    (void)shortcut_parse(text, file, &s.s);
    return s;
}

/* The Menu's folder: a shortcut there is a row of the Menu, one in a folder
 * a row of the submenu of that name (RIO's own or a new one), one called as
 * a row already there takes its place; with the folder empty again the Menu
 * is RIO's own. */
static void test_shortcuts_of_the_menu_folder_are_rows(void) {
    struct launch_shortcut s[5], many[LAUNCH_SHORTCUTS];
    struct menu m;
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t own = 0, was_own = 0, games = 0, was_games = 0, count = 0, n;
    const struct launch_entry *e;
    (void)launch_menu(&was_own);
    (void)launch_category(LAUNCH_GAMES, &was_games);
    s[0] = in_folder("", "Name=Notes\nTarget=/usr/bin/rio-edit\nArguments=/root/notes.txt\nIcon=text\n", "n.lnk");
    s[1] = in_folder("games", "Target=/usr/bin/rio-newgame\nArguments=-quality low\n", "New Game.lnk");
    s[2] = in_folder("Work", "Name=Ledger\nTarget=/usr/bin/rio-calc\n", "l.lnk");
    s[3] = in_folder("Games", "Name=kulki\nTarget=/usr/bin/rio-kulki\nArguments=-big\n", "k.lnk");
    s[4] = in_folder("Work", "Name=Names nothing to start\n", "x.lnk");
    CHECK(launch_take_shortcuts(s, 5) && !launch_take_shortcuts(s, 5));
    e = launch_menu(&own);
    CHECK(own == was_own + 1 && strcmp(e[own - 1].label, "Notes") == 0 && e[own - 1].icon == ICON_TEXT);
    CHECK(strcmp(e[own - 1].argv[1], "/root/notes.txt") == 0 && e[own - 1].argv[2] == NULL);
    e = launch_category(LAUNCH_GAMES, &games);
    CHECK(games == was_games + 1 && strcmp(e[games - 1].label, "New Game") == 0 && strcmp(e[games - 1].argv[2], "low") == 0);
    for (n = 0; n < games && strcmp(e[n].argv[0], "/usr/bin/rio-kulki") != 0; n++) {
    }
    CHECK(n < games - 1 && strcmp(e[n].label, "kulki") == 0 && strcmp(e[n].argv[1], "-big") == 0); /* in the old row's place */
    CHECK(launch_categories() == LAUNCH_CATEGORIES + 1 && strcmp(launch_category_name((enum launch_category)LAUNCH_CATEGORIES), "Work") == 0);
    e = launch_category((enum launch_category)LAUNCH_CATEGORIES, &count);
    CHECK(count == 1 && strcmp(e[0].label, "Ledger") == 0 && launch_category_icon((enum launch_category)LAUNCH_CATEGORIES) == ICON_FOLDER);
    menu_reset(&m);
    n = menu_rows(&m, rows, MENU_ROWS_MAX);
    CHECK(n == own + LAUNCH_CATEGORIES + 1 && strcmp(rows[n - 1].label, "Work") == 0 && rows[n - 1].entry == NULL);
    snprintf(m.search, sizeof m.search, "ledg");
    CHECK(menu_rows(&m, rows, MENU_ROWS_MAX) == 1 && strcmp(rows[0].entry->argv[0], "/usr/bin/rio-calc") == 0);
    CHECK(launch_icon_for("Notes: a") == ICON_TEXT);
    for (uint32_t i = 0; i < LAUNCH_SHORTCUTS; i++) { /* more folders and rows than there is room for: left out, nothing overrun */
        char folder[LAUNCH_FOLDER_NAME], text[64];
        snprintf(folder, sizeof folder, "F%u", i / 2u);
        snprintf(text, sizeof text, "Name=P%u\nTarget=/bin/p\n", i);
        many[i] = in_folder(i < 20u ? "" : folder, text, "p.lnk");
    }
    CHECK(launch_take_shortcuts(many, LAUNCH_SHORTCUTS + 9u) && launch_categories() == LAUNCH_SUBMENUS);
    (void)launch_menu(&own);
    CHECK(own == LAUNCH_OWN_ROWS);
    menu_reset(&m);
    CHECK(menu_rows(&m, rows, MENU_ROWS_MAX) == MENU_ROWS_MAX && menu_place(&m, (struct canvas_rect){0, 0, 80, 30}, 720).h <= 704);
    CHECK(launch_take_shortcuts(NULL, 0) && launch_categories() == LAUNCH_CATEGORIES);
    (void)launch_menu(&own);
    (void)launch_category(LAUNCH_GAMES, &games);
    CHECK(own == was_own && games == was_games);
}

/* A desktop icon's right-click menu: where the press was, kept on the screen, its rows found by where they lie. */
static void test_an_icons_menu_lies_where_the_press_was(void) {
    struct canvas_rect at = menu_icon_place(2, 70, 400, 1280, 720);
    CHECK(at.x == 70 && at.y == 400 && at.w == MENU_ICON_WIDTH && at.h > 2 * 30);
    at = menu_icon_place(2, 1270, 715, 1280, 720); /* at the screen's corner: moved in */
    CHECK(at.x + at.w == 1280 && at.y + at.h == 720);
    CHECK(menu_icon_row_at(2, 10, 10) == 0 && menu_icon_row_at(2, 10, at.h - 10) == 1);
    CHECK(menu_icon_row_at(2, 10, 0) == -1 && menu_icon_row_at(2, 10, at.h + 40) == -1 && menu_icon_row_at(2, -3, 10) == -1);
}

int main(void) {
    RUN(test_rows_are_programs_then_submenus);
    RUN(test_search_finds_programs_everywhere);
    RUN(test_escape_and_backspace);
    RUN(test_pointer_opens_submenus_and_presses_start);
    RUN(test_sheets_stay_on_the_screen);
    RUN(test_keys_move_and_open);
    RUN(test_the_pictures_draw);
    RUN(test_shortcuts_of_the_menu_folder_are_rows);
    RUN(test_an_icons_menu_lies_where_the_press_was);
    return check_failures != 0;
}
