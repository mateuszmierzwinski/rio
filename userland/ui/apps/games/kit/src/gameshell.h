/* gameshell — the window every one of RIO's games lives in (plan E5.9): the
 * connection, the window, the font, the menu bar, the "How to play" sheet
 * and the loop of events. A game gives its menus, its help and four calls:
 * draw, an item chosen, a press, the clock. The shell draws the game, then
 * the menu, then the sheet, and says the change (ui_damage).
 *
 * The choices of who plays (two people, or the computer at one of three
 * strengths) are here too, pure: the two board games offer the same ones. */
#ifndef RIO_GAMESHELL_H
#define RIO_GAMESHELL_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "gamekit.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"

#define GAMESHELL_TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* a game's first row: under the tab and the menu bar */
#define GAMESHELL_HELP_LINES 10u
#define GAMESHELL_STRENGTHS 3u

/* Where things stand in a game's room: the strip that says how the game
 * stands across its top, and for the games on a board of eight by eight the
 * board under it, which sets the room's size. */
#define GAMESHELL_PAD 16
#define GAMESHELL_STRIP_H 36
#define GAMESHELL_BOARD_SIDE 8
#define GAMESHELL_BOARD_CELL 54
#define GAMESHELL_BOARD_ROOM_W (GAMESHELL_BOARD_CELL * GAMESHELL_BOARD_SIDE + 2 * GAMESHELL_PAD)
#define GAMESHELL_BOARD_ROOM_H (GAMESHELL_BOARD_CELL * GAMESHELL_BOARD_SIDE + GAMESHELL_STRIP_H + 3 * GAMESHELL_PAD)

/* The strip's place in a room, and what is left of the room under it. */
struct canvas_rect gameshell_strip(struct canvas_rect room);
struct canvas_rect gameshell_under_the_strip(struct canvas_rect room);

/* The room of a game `width` by `height` under the menu bar, as the shell
 * gives it to the game's draw. */
struct canvas_rect gameshell_room(int32_t width, int32_t height);

/* The board of eight by eight in a room of GAMESHELL_BOARD_ROOM_W by _H. */
struct gamekit_grid gameshell_board(void);

/* The items the shell knows: a game uses these numbers in its menus, and
 * its own below GAMESHELL_ID_CLOSE. */
enum {
    GAMESHELL_ID_CLOSE = 0x7000, /* the shell's own: the program ends */
    GAMESHELL_ID_HELP,           /* the shell's own: the sheet of how to play */
    GAMESHELL_ID_NEW,            /* the game's: a new game */
    GAMESHELL_ID_TWO_PLAYERS,
    GAMESHELL_ID_STRENGTH,       /* and the two after it: the computer's three strengths */
};

/* Who plays the second side. */
struct gameshell_opponent {
    bool two_players;
    uint32_t strength; /* the computer's, below GAMESHELL_STRENGTHS */
};

/* The Game menu of a game against an opponent (New game, the opponent's
 * choices with the one that is on marked, Close), and the Help menu of any
 * game. The items are the shell's own. */
struct ui_menu_title gameshell_opponent_menu(const struct gameshell_opponent *o);
struct ui_menu_title gameshell_help_menu(void);

/* The marks of `items` set to the choice that is on. */
void gameshell_opponent_mark(struct ui_menu_item *item, uint32_t items, const struct gameshell_opponent *o);

/* An item chosen: the opponent changed when it was one of the choices
 * (true), and nothing otherwise (false). */
bool gameshell_opponent_choose(struct gameshell_opponent *o, uint32_t id);

/* Whether the computer moves now: it plays the second side, it is that
 * side's move, and `wait_ms` went by since the last move (so that a person
 * sees their own move before the answer). */
bool gameshell_computer_is_due(const struct gameshell_opponent *o, bool second_to_move, int64_t since_ms, int64_t wait_ms);

/* A game, as the shell runs it. */
struct gameshell_game {
    const char *program; /* its binary's name, for what it says on stderr */
    const char *title;   /* the window's */
    int32_t width, height; /* the game's room under the menu bar */
    struct ui_menu_title *menu;
    uint32_t menus;
    const char *const *help; /* the lines of "How to play", GAMESHELL_HELP_LINES at most */
    uint32_t help_lines;
    /* Everything of the game drawn into `room` (cleared before). */
    void (*draw)(struct canvas *c, const struct canvas_font *font, struct canvas_rect room);
    /* A menu item that is not the shell's own was chosen. */
    void (*chosen)(uint32_t id);
    /* A button went down at (x, y) of the window: the left one, or the right. */
    void (*pressed)(int32_t x, int32_t y, bool right);
    /* Called several times a second with the clock: true when the picture changed. */
    bool (*tick)(int64_t now_ms);
};

/* The milliseconds of a clock that only goes forward. */
int64_t gameshell_now_ms(void);

/* Opens the window and runs the game until it is closed. The program's
 * exit status: 0, or 1 when there was no font or no display server. */
int gameshell_run(const struct gameshell_game *game);

#endif
