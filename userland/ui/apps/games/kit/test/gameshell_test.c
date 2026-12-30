/* gameshell: who plays the second side (the menu's marks, a choice, when
 * the computer moves) and where a game's parts stand. The window itself
 * needs a display server and is not tested here. */
#include "gameshell.h"

#include "check.h"

static bool is_marked(const struct ui_menu_title *menu, uint32_t id) {
    for (uint32_t i = 0; i < menu->items; i++) {
        if (menu->item[i].id == id) {
            return menu->item[i].checked;
        }
    }
    return false;
}

static uint32_t marks(const struct ui_menu_title *menu) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < menu->items; i++) {
        n += menu->item[i].checked ? 1u : 0u;
    }
    return n;
}

static void test_the_menu_marks_the_choice_that_is_on(void) {
    struct gameshell_opponent o = {.two_players = false, .strength = 1};
    struct ui_menu_title menu = gameshell_opponent_menu(&o);
    CHECK(marks(&menu) == 1u && is_marked(&menu, GAMESHELL_ID_STRENGTH + 1));
    o.two_players = true;
    menu = gameshell_opponent_menu(&o);
    CHECK(marks(&menu) == 1u && is_marked(&menu, GAMESHELL_ID_TWO_PLAYERS));
    o = (struct gameshell_opponent){.strength = 99}; /* no such strength: nothing is marked, nothing breaks */
    menu = gameshell_opponent_menu(&o);
    CHECK(marks(&menu) == 0u);
}

static void test_the_menus_hold_what_a_game_needs(void) {
    struct gameshell_opponent o = {0};
    struct ui_menu_title game = gameshell_opponent_menu(&o), help = gameshell_help_menu();
    bool has_new = false, has_close = false;
    for (uint32_t i = 0; i < game.items; i++) {
        has_new = has_new || game.item[i].id == GAMESHELL_ID_NEW;
        has_close = has_close || game.item[i].id == GAMESHELL_ID_CLOSE;
        CHECK((game.item[i].label == NULL) == (game.item[i].id == 0)); /* a line has no number, an item has one */
    }
    CHECK(has_new && has_close);
    CHECK(help.items == 1u && help.item[0].id == GAMESHELL_ID_HELP);
}

static void test_a_choice_changes_the_opponent(void) {
    struct gameshell_opponent o = {.two_players = true, .strength = 0};
    CHECK(gameshell_opponent_choose(&o, GAMESHELL_ID_STRENGTH + 2) && !o.two_players && o.strength == 2u);
    CHECK(gameshell_opponent_choose(&o, GAMESHELL_ID_TWO_PLAYERS) && o.two_players && o.strength == 2u);
    CHECK(gameshell_opponent_choose(&o, GAMESHELL_ID_STRENGTH) && !o.two_players && o.strength == 0u);
}

static void test_other_items_are_not_a_choice(void) {
    struct gameshell_opponent o = {.two_players = false, .strength = 1};
    CHECK(!gameshell_opponent_choose(&o, GAMESHELL_ID_NEW) && !gameshell_opponent_choose(&o, GAMESHELL_ID_CLOSE));
    CHECK(!gameshell_opponent_choose(&o, GAMESHELL_ID_STRENGTH + GAMESHELL_STRENGTHS)); /* one past the strengths */
    CHECK(!gameshell_opponent_choose(&o, 0) && !gameshell_opponent_choose(&o, 0xffffffffu));
    CHECK(!o.two_players && o.strength == 1u);
}

static void test_when_the_computer_moves(void) {
    struct gameshell_opponent computer = {.two_players = false}, person = {.two_players = true};
    CHECK(gameshell_computer_is_due(&computer, true, 450, 450));
    CHECK(!gameshell_computer_is_due(&computer, true, 449, 450));  /* too soon */
    CHECK(!gameshell_computer_is_due(&computer, false, 9999, 450)); /* not its side's move */
    CHECK(!gameshell_computer_is_due(&person, true, 9999, 450));    /* two people play */
}

static void test_where_a_game_s_parts_stand(void) {
    struct canvas_rect room = gameshell_room(500, 400), strip = gameshell_strip(room), under = gameshell_under_the_strip(room);
    CHECK(room.x == 0 && room.y == GAMESHELL_TOP && room.w == 500 && room.h == 400);
    CHECK(strip.x == GAMESHELL_PAD && strip.y == GAMESHELL_TOP + GAMESHELL_PAD && strip.h == GAMESHELL_STRIP_H);
    CHECK(strip.x + strip.w == 500 - GAMESHELL_PAD);
    CHECK(under.y == strip.y + strip.h + GAMESHELL_PAD); /* under the strip, a gap between */
    CHECK(under.y + under.h == room.y + room.h - GAMESHELL_PAD && under.x == strip.x && under.w == strip.w);
}

static void test_the_board_of_eight_fills_its_room(void) {
    struct gamekit_grid board = gameshell_board();
    struct canvas_rect last = gamekit_grid_cell(&board, 7, 7);
    CHECK(board.cols == 8 && board.rows == 8 && board.cell == GAMESHELL_BOARD_CELL);
    CHECK(board.x == GAMESHELL_PAD && board.y == GAMESHELL_TOP + GAMESHELL_STRIP_H + 2 * GAMESHELL_PAD);
    CHECK(last.x + last.w == GAMESHELL_BOARD_ROOM_W - GAMESHELL_PAD);
    CHECK(last.y + last.h == GAMESHELL_TOP + GAMESHELL_BOARD_ROOM_H - GAMESHELL_PAD);
}

int main(void) {
    RUN(test_the_menu_marks_the_choice_that_is_on);
    RUN(test_the_menus_hold_what_a_game_needs);
    RUN(test_a_choice_changes_the_opponent);
    RUN(test_other_items_are_not_a_choice);
    RUN(test_when_the_computer_moves);
    RUN(test_where_a_game_s_parts_stand);
    RUN(test_the_board_of_eight_fills_its_room);
    return check_failures == 0 ? 0 : 1;
}
