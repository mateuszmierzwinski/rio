/* rio-flipside — Flipside (plan E5.9): RIO's disc-flipping game.
 *
 * Indigo (dark, a person, first to move) against Pearl (light: the computer
 * at one of three strengths, or a second person at the same machine). A
 * press on a marked square lays a disc there and turns over every line of
 * the other side's discs it closes in. A side with no move passes; the game
 * ends when neither has one.
 *
 *   rio-flipside
 */
#include <stdio.h>

#include "canvas.h"
#include "flipside.h"
#include "gamekit.h"
#include "gameshell.h"
#include "look.h"

#define CELL GAMESHELL_BOARD_CELL
#define ANSWER_MS 450 /* the computer waits this long, so that a person sees their own move first */

static struct {
    struct flipside game;
    struct gameshell_opponent opponent;
    struct gamekit_random random;
    int32_t last;         /* the square of the last disc laid, or -1 */
    int64_t last_ms;      /* when it was laid */
} g = {.opponent = {.strength = FLIPSIDE_KEEN}};

static struct ui_menu_title menus[2];

static const char *const how_to_play[] = {
    "Indigo moves first; then the sides take turns.",
    "Lay a disc so that a straight line of the other side's discs",
    "lies between it and another disc of your own.",
    "Every disc closed in so, in any direction, turns over.",
    "A move must turn at least one disc: the dots mark where.",
    "A side that cannot move passes. When neither can, it is over:",
    "the side with more discs wins.",
};

static const char *name_of(uint8_t side) {
    return side == FLIPSIDE_DARK ? "Indigo" : "Pearl";
}

static void new_game(void) {
    flipside_new(&g.game);
    g.last = -1;
    g.last_ms = gameshell_now_ms();
}

/* Whether the side to move is the computer's (Pearl, unless two people play). */
static bool computer_to_move(void) {
    return !g.game.over && !g.opponent.two_players && g.game.turn == FLIPSIDE_LIGHT;
}

static void lay_a_disc(int32_t square) {
    if (flipside_play(&g.game, square)) {
        g.last = square;
        g.last_ms = gameshell_now_ms();
    }
}

static void on_press(int32_t x, int32_t y, bool right) {
    struct gamekit_grid grid = gameshell_board();
    int32_t col = 0, row = 0;
    if (right || computer_to_move() || !gamekit_grid_at(&grid, x, y, &col, &row)) {
        return;
    }
    lay_a_disc(row * FLIPSIDE_SIDE + col);
}

static void on_item(uint32_t id) {
    if (id == GAMESHELL_ID_NEW) {
        new_game();
    } else if (gameshell_opponent_choose(&g.opponent, id)) {
        menus[0] = gameshell_opponent_menu(&g.opponent);
        g.last_ms = gameshell_now_ms();
    }
}

/* The computer's move, once a person has had time to see their own. */
static bool on_tick(int64_t now_ms) {
    bool pearl_to_move = !g.game.over && g.game.turn == FLIPSIDE_LIGHT;
    if (!gameshell_computer_is_due(&g.opponent, pearl_to_move, now_ms - g.last_ms, ANSWER_MS)) {
        return false;
    }
    lay_a_disc(flipside_choose(&g.game, (enum flipside_strength)g.opponent.strength, FLIPSIDE_NODE_LIMIT, &g.random).square);
    return true;
}

/* ── the picture ──────────────────────────────────────────────────────── */

static void draw_the_disc(struct canvas *c, struct canvas_rect cell, uint8_t side, bool last) {
    canvas_color body = side == FLIPSIDE_DARK ? canvas_rgba(62, 66, 150, 255) : canvas_rgba(244, 240, 232, 255);
    canvas_color rim = side == FLIPSIDE_DARK ? canvas_rgba(30, 32, 84, 255) : canvas_rgba(196, 190, 180, 255);
    gamekit_disc(c, cell, CELL / 9, body, rim);
    if (last) {
        gamekit_dot(c, cell, CELL / 8, canvas_rgba(46, 204, 180, 255));
    }
}

/* One square: its plate, its disc, or the dot that says a person may move there. */
static void draw_the_square(struct canvas *c, const struct gamekit_grid *grid, int32_t square, bool hints) {
    struct canvas_rect cell = gamekit_grid_cell(grid, square % FLIPSIDE_SIDE, square / FLIPSIDE_SIDE);
    bool shaded = (square / FLIPSIDE_SIDE + square % FLIPSIDE_SIDE) % 2 == 1;
    gamekit_tile(c, cell, look_field(shaded ? 110 : 150));
    if (g.game.cell[square] != FLIPSIDE_EMPTY) {
        draw_the_disc(c, cell, g.game.cell[square], square == g.last);
    } else if (hints && flipside_flips(&g.game, g.game.turn, square) != 0) {
        gamekit_dot(c, cell, CELL / 5, canvas_rgba(46, 204, 180, 190));
    }
}

/* What the strip says at its right: who won, who passed, whose move it is. */
static void say_the_turn(char *text, size_t room) {
    uint32_t dark = flipside_count(&g.game, FLIPSIDE_DARK), light = flipside_count(&g.game, FLIPSIDE_LIGHT);
    if (g.game.over && dark == light) {
        snprintf(text, room, "A draw.");
    } else if (g.game.over) {
        snprintf(text, room, "%s wins.", name_of(dark > light ? FLIPSIDE_DARK : FLIPSIDE_LIGHT));
    } else if (g.game.passed != FLIPSIDE_EMPTY) {
        snprintf(text, room, "%s cannot move and passes: %s again", name_of(g.game.passed), name_of(g.game.turn));
    } else {
        snprintf(text, room, "%s to move", name_of(g.game.turn));
    }
}

static void draw(struct canvas *c, const struct canvas_font *font, struct canvas_rect room) {
    struct gamekit_grid grid = gameshell_board();
    char count[64], turn[96];
    snprintf(count, sizeof count, "Indigo %u    Pearl %u", (unsigned)flipside_count(&g.game, FLIPSIDE_DARK),
             (unsigned)flipside_count(&g.game, FLIPSIDE_LIGHT));
    say_the_turn(turn, sizeof turn);
    gamekit_status(c, font, gameshell_strip(room), count, turn);
    for (int32_t square = 0; square < FLIPSIDE_SQUARES; square++) {
        draw_the_square(c, &grid, square, !g.game.over && !computer_to_move());
    }
}

int main(void) {
    static const struct gameshell_game game = {
        .program = "rio-flipside", .title = "Flipside", .width = GAMESHELL_BOARD_ROOM_W, .height = GAMESHELL_BOARD_ROOM_H, .menu = menus, .menus = 2,
        .help = how_to_play, .help_lines = sizeof how_to_play / sizeof how_to_play[0],
        .draw = draw, .chosen = on_item, .pressed = on_press, .tick = on_tick,
    };
    menus[0] = gameshell_opponent_menu(&g.opponent);
    menus[1] = gameshell_help_menu();
    gamekit_random_from_system(&g.random);
    new_game();
    return gameshell_run(&game);
}
