#include "menus.h"

static struct ui_menu_item file_items[] = {
    {"New", DO_NEW, false},   {"Open...", DO_OPEN, false},                       {"Save", DO_SAVE, false},
    {"Save as...", DO_SAVE_AS, false}, {NULL, 0, false}, {"Save picture as PNG...", DO_SAVE_PICTURE, false},
    {NULL, 0, false},         {"Quit", DO_QUIT, false},
};

#define FIRST_SPEED_ITEM 4u
static struct ui_menu_item turtle_items[] = {
    {"Run the program", DO_RUN, false}, {"Stop", DO_STOP, false},        {"Clear the field", DO_CLEAR, false},
    {NULL, 0, false},                   {"Step by step", DO_SPEED, false}, {"Slow", DO_SPEED + 1, false},
    {"Fast", DO_SPEED + 2, false},      {"At once", DO_SPEED + 3, false},  {"Next step", DO_NEXT_STEP, false},
};

static struct ui_menu_item lesson_items[] = {
    {"Show all lessons...", DO_LESSONS, false}, {"Next lesson", DO_NEXT_LESSON, false},
    {"Previous lesson", DO_PREVIOUS_LESSON, false}, {NULL, 0, false}, {"Free play", DO_FREE_PLAY, false},
};

enum { ITEM_CLASSIC = 0, ITEM_C = 1, ITEM_GRID = 3, ITEM_COORDINATES = 4 };
static struct ui_menu_item view_items[] = {
    {"Classic Logo", DO_STYLE_CLASSIC, false}, {"C-like", DO_STYLE_C, false}, {NULL, 0, false},
    {"Show grid", DO_GRID, false},             {"Show coordinates", DO_COORDINATES, false},
};

static struct ui_menu_item help_items[] = {{"What the turtle understands", DO_HELP, false}};

static struct ui_menu_title titles[MENUS_TITLES] = {
    {"File", file_items, 8}, {"Turtle", turtle_items, 9}, {"Lessons", lesson_items, 5},
    {"View", view_items, 5}, {"Help", help_items, 1},
};

void menus_begin(struct ui_menu *menu, const struct canvas_font *font, int32_t top) {
    ui_menu_init(menu, font, top, titles, MENUS_TITLES);
}

void menus_mark(const struct app *a) {
    for (uint32_t speed = 0; speed < SPEEDS; speed++) {
        turtle_items[FIRST_SPEED_ITEM + speed].checked = (uint32_t)a->speed == speed;
    }
    view_items[ITEM_CLASSIC].checked = a->style == STYLE_CLASSIC;
    view_items[ITEM_C].checked = a->style == STYLE_C;
    view_items[ITEM_GRID].checked = a->grid;
    view_items[ITEM_COORDINATES].checked = a->coordinates;
}
