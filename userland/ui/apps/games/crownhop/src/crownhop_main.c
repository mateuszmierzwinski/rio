/* rio-crownhop — Crownhop (plan E5.9): RIO's draughts game, by the common
 * English rules (crownhop.h says them in full).
 *
 * Amber (a person, at the foot of the board, first to move) against Teal
 * (the computer at one of three strengths, or a second person at the same
 * machine). A press picks up a ringed piece; a press on a dotted square
 * moves it there. In a chain of jumps each landing is pressed in turn.
 *
 *   rio-crownhop
 */
#include <stdio.h>

#include "canvas.h"
#include "crownhop.h"
#include "effects.h"
#include "gamekit.h"
#include "gameshell.h"
#include "look.h"

#define CELL GAMESHELL_BOARD_CELL
#define ANSWER_MS 450 /* the computer waits this long, so that a person sees their own move first */
#define MARK canvas_rgba(46, 204, 180, 255)

static struct {
    struct crownhop game;
    struct gameshell_opponent opponent;
    struct gamekit_random random;
    struct crownhop_move legal[CROWNHOP_MOVES_MAX]; /* the side to move's, while the game runs */
    uint32_t legal_count;
    struct crownhop_pick pick; /* what a person has pressed of a move */
    int32_t last;              /* where the last move ended, or -1 */
    int64_t last_ms;           /* when it was made */
} g = {.opponent = {.strength = CROWNHOP_KEEN}};

static struct ui_menu_title menus[2];

static const char *const how_to_play[] = {
    "Amber moves first, up the board; Teal moves down.",
    "A man steps one dark square diagonally forward.",
    "It jumps a neighbouring piece of the other side onto the",
    "empty square behind it and takes it. A jump must be made,",
    "and goes on while the piece can jump again from its landing.",
    "A man that reaches the far row is crowned; its move ends.",
    "A king steps and jumps forward and backward.",
    "Press a ringed piece, then each dotted square it goes to.",
    "The side that cannot move loses. A draw: a position a third",
    "time, or 40 moves each with nothing taken and no man moved.",
};

static const char *name_of(uint8_t side) {
    return side == CROWNHOP_AMBER ? "Amber" : "Teal";
}

/* The legal moves of the position that is there now, and nothing picked up. */
static void look_at_the_position(void) {
    g.legal_count = g.game.outcome == CROWNHOP_PLAYING ? crownhop_moves(&g.game.board, g.legal) : 0;
    crownhop_pick_clear(&g.pick);
}

static void new_game(void) {
    crownhop_new(&g.game);
    g.last = -1;
    g.last_ms = gameshell_now_ms();
    look_at_the_position();
}

static void make_the_move(const struct crownhop_move *m) {
    struct crownhop_move made = *m; /* `m` may be one of g.legal, which is made anew below */
    if (crownhop_play(&g.game, &made)) {
        g.last = made.to[made.steps - 1u];
        g.last_ms = gameshell_now_ms();
        look_at_the_position();
    }
}

static bool computer_to_move(void) {
    return g.game.outcome == CROWNHOP_PLAYING && !g.opponent.two_players && g.game.board.turn == CROWNHOP_TEAL;
}

static void on_press(int32_t x, int32_t y, bool right) {
    struct gamekit_grid grid = gameshell_board();
    int32_t col = 0, row = 0;
    uint32_t move = 0;
    if (right || computer_to_move() || !gamekit_grid_at(&grid, x, y, &col, &row)) {
        return;
    }
    if (crownhop_pick_square(&g.pick, g.legal, g.legal_count, row * CROWNHOP_SIDE + col, &move) == CROWNHOP_PICK_MOVE) {
        make_the_move(&g.legal[move]);
    }
}

static void on_item(uint32_t id) {
    if (id == GAMESHELL_ID_NEW) {
        new_game();
    } else if (gameshell_opponent_choose(&g.opponent, id)) {
        menus[0] = gameshell_opponent_menu(&g.opponent);
        g.last_ms = gameshell_now_ms();
        crownhop_pick_clear(&g.pick);
    }
}

/* The computer's move, once a person has had time to see their own. */
static bool on_tick(int64_t now_ms) {
    bool teal_to_move = g.game.outcome == CROWNHOP_PLAYING && g.game.board.turn == CROWNHOP_TEAL;
    struct crownhop_choice choice;
    if (!gameshell_computer_is_due(&g.opponent, teal_to_move, now_ms - g.last_ms, ANSWER_MS)) {
        return false;
    }
    choice = crownhop_choose(&g.game.board, (enum crownhop_strength)g.opponent.strength, CROWNHOP_NODE_LIMIT, &g.random);
    if (choice.found) {
        make_the_move(&choice.move);
    }
    return true;
}

/* ── the picture ──────────────────────────────────────────────────────── */

/* A king's crown on its piece: three points on a band. */
static void draw_the_crown(struct canvas *c, struct canvas_rect cell, canvas_color color) {
    float left = (float)cell.x + (float)cell.w * 0.30f, wide = (float)cell.w * 0.40f;
    float foot = (float)cell.y + (float)cell.h * 0.60f, tip = (float)cell.y + (float)cell.h * 0.34f;
    for (int32_t point = 0; point < 3; point++) {
        float from = left + wide * (float)point / 3.0f;
        const float spike[6] = {from, foot, from + wide / 3.0f, foot, from + wide / 6.0f, tip};
        canvas_triangle(c, spike, color);
    }
    canvas_fill_over(c, (struct canvas_rect){(int32_t)left, (int32_t)foot, (int32_t)wide + 1, cell.h / 12 + 1}, color);
}

static void draw_the_piece(struct canvas *c, struct canvas_rect cell, uint8_t piece) {
    bool amber = crownhop_side_of(piece) == CROWNHOP_AMBER;
    canvas_color body = amber ? canvas_rgba(240, 170, 50, 255) : canvas_rgba(30, 150, 150, 255);
    canvas_color rim = amber ? canvas_rgba(170, 104, 16, 255) : canvas_rgba(12, 88, 92, 255);
    gamekit_disc(c, cell, CELL / 9, body, rim);
    if ((piece & CROWNHOP_KING) != 0) {
        draw_the_crown(c, cell, canvas_rgba(255, 252, 240, 240));
    }
}

/* The ring around a piece: a mark's disc under it, wider than the piece. */
static void draw_a_ring(struct canvas *c, struct canvas_rect cell, canvas_color color) {
    gamekit_dot(c, cell, CELL - 2 * (CELL / 9) + 8, color);
}

/* Whether a legal move starts on `square`: its piece may (or, with a jump there, must) move. */
static bool can_start_from(int32_t square) {
    struct crownhop_pick from = {.from = square};
    for (uint32_t i = 0; i < g.legal_count; i++) {
        if (crownhop_pick_follows(&from, &g.legal[i])) {
            return true;
        }
    }
    return false;
}

/* Whether the piece picked up may land on `square` next. */
static bool can_land_on(int32_t square) {
    for (uint32_t i = 0; i < g.legal_count; i++) {
        const struct crownhop_move *m = &g.legal[i];
        if (crownhop_pick_follows(&g.pick, m) && g.pick.steps < m->steps && m->to[g.pick.steps] == square) {
            return true;
        }
    }
    return false;
}

/* The board a person sees: with the piece picked up standing where its pressed landings took it. */
static struct crownhop_board board_shown(void) {
    struct crownhop_board shown = g.game.board;
    for (uint32_t i = 0; i < g.legal_count && g.pick.from >= 0; i++) {
        if (crownhop_pick_follows(&g.pick, &g.legal[i])) {
            crownhop_board_partway(&shown, &g.legal[i], g.pick.steps);
            break;
        }
    }
    return shown;
}

/* Where the piece picked up stands now: its last pressed landing, or where it was. */
static int32_t picked_square(void) {
    return g.pick.steps > 0 ? g.pick.to[g.pick.steps - 1u] : g.pick.from;
}

/* One square: its plate (the dark ones are played on), the rings and dots a
 * person moves by, and its piece. */
static void draw_the_square(struct canvas *c, const struct gamekit_grid *grid, const struct crownhop_board *shown, int32_t square) {
    struct canvas_rect cell = gamekit_grid_cell(grid, square % CROWNHOP_SIDE, square / CROWNHOP_SIDE);
    bool dark = (square / CROWNHOP_SIDE + square % CROWNHOP_SIDE) % 2 == 1, mine = !computer_to_move();
    gamekit_tile(c, cell, dark ? canvas_rgba(40, 52, 70, 150) : look_field(150));
    if (mine && g.pick.from >= 0 && square == picked_square()) {
        draw_a_ring(c, cell, MARK);
    } else if (mine && g.pick.from < 0 && can_start_from(square)) {
        draw_a_ring(c, cell, canvas_rgba(46, 204, 180, 120));
    }
    if (shown->cell[square] != CROWNHOP_EMPTY) {
        draw_the_piece(c, cell, shown->cell[square]);
    }
    if (mine && g.pick.from >= 0 && can_land_on(square)) {
        gamekit_dot(c, cell, CELL / 4, MARK);
    } else if (square == g.last && g.pick.from < 0) {
        gamekit_dot(c, cell, CELL / 9, canvas_rgba(255, 255, 255, 210));
    }
}

/* What the strip says at its right: how the game ended, or whose move it is and whether it must jump. */
static void say_the_turn(char *text, size_t room) {
    static const char *const ended[] = {"", "Amber wins.", "Teal wins.", "A draw: the position came a third time.",
                                        "A draw: 40 moves each with nothing taken."};
    bool must_jump = g.legal_count != 0 && g.legal[0].capture;
    if (g.game.outcome != CROWNHOP_PLAYING) {
        snprintf(text, room, "%s", ended[g.game.outcome]);
    } else {
        snprintf(text, room, must_jump ? "%s to move, and must jump" : "%s to move", name_of(g.game.board.turn));
    }
}

static uint32_t pieces_of(uint8_t side) {
    uint32_t n = 0;
    for (int32_t square = 0; square < CROWNHOP_SQUARES; square++) {
        n += crownhop_side_of(g.game.board.cell[square]) == side ? 1u : 0u;
    }
    return n;
}

static void draw(struct canvas *c, const struct canvas_font *font, struct canvas_rect room) {
    struct gamekit_grid grid = gameshell_board();
    struct crownhop_board shown = board_shown();
    char count[64], turn[96];
    snprintf(count, sizeof count, "Amber %u    Teal %u", (unsigned)pieces_of(CROWNHOP_AMBER), (unsigned)pieces_of(CROWNHOP_TEAL));
    say_the_turn(turn, sizeof turn);
    gamekit_status(c, font, gameshell_strip(room), count, turn);
    for (int32_t square = 0; square < CROWNHOP_SQUARES; square++) {
        draw_the_square(c, &grid, &shown, square);
    }
}

int main(void) {
    static const struct gameshell_game game = {
        .program = "rio-crownhop", .title = "Crownhop", .width = GAMESHELL_BOARD_ROOM_W, .height = GAMESHELL_BOARD_ROOM_H, .menu = menus, .menus = 2,
        .help = how_to_play, .help_lines = sizeof how_to_play / sizeof how_to_play[0],
        .draw = draw, .chosen = on_item, .pressed = on_press, .tick = on_tick,
    };
    menus[0] = gameshell_opponent_menu(&g.opponent);
    menus[1] = gameshell_help_menu();
    gamekit_random_from_system(&g.random);
    new_game();
    return gameshell_run(&game);
}
