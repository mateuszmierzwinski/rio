/* rio-kulki — Kulki, "five in a row" (plan E5.9): RIO's ball-lines puzzle on
 * the native toolkit.
 *
 * The board is at the left; at the right the score, the best score so far
 * and the three balls that fall next. A press on a ball picks it, a press on
 * an empty cell sends it there along the shortest way, which is shown as it
 * goes; a cell it cannot reach is marked for a moment and the side says "No
 * way there". The rules are src/kulki.h; this file is the window.
 *
 *   rio-kulki
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "canvas.h"
#include "effects.h"
#include "kulki.h"
#include "look.h"
#include "scorefile.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"

#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define PAD 12
#define CELL 44
#define BOARD (CELL * (int32_t)KULKI_SIDE)
#define SIDE_X (PAD + BOARD + PAD + 4)
#define SIDE_W 176
#define WIN_W (SIDE_X + SIDE_W + PAD)
#define WIN_H (TOP + PAD + BOARD + PAD)
#define NO_CELL KULKI_CELLS
#define STEP_MS 28     /* a travelling ball's time in each cell */
#define REFUSED_MS 700 /* how long a cell that cannot be reached stays marked */
#define IDLE_MS 1000
#define ACCENT canvas_rgba(46, 204, 180, 255)
#define REFUSAL canvas_rgba(226, 74, 74, 200)
#define KEY_BACKSPACE 0xff08u
#define KEY_ESCAPE 0xff1bu

enum { ID_NEW = 1, ID_UNDO, ID_CLOSE, ID_HOW, ID_HELP_ROW };

/* A ball on its way: the cells it passes, and which of them it is in. */
struct travel {
    uint8_t way[KULKI_CELLS];
    uint32_t cells, at;
    bool going;
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup help;
    struct kulki game;
    struct travel travel;
    uint32_t picked;        /* the ball that was pressed, or NO_CELL */
    uint32_t refused;       /* the cell that could not be reached, or NO_CELL */
    int64_t refused_until;
    uint32_t best;          /* the best score of the games before this one */
    char best_path[SCOREFILE_PATH];
    uint32_t buttons;       /* the pointer's, at the last event */
    char note[64];
    bool closing;
} s = {.picked = NO_CELL, .refused = NO_CELL};

static struct ui_menu_item game_items[] = {{"New", ID_NEW, false}, {"Undo", ID_UNDO, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item help_items[] = {{"How to play", ID_HOW, false}};
static struct ui_menu_title titles[] = {{"Game", game_items, 4}, {"Help", help_items, 1}};

/* How to play, as the rows of a popup: a press anywhere shuts it. */
static const struct ui_popup_item how_to_play[] = {
    {.label = "Press a ball, then the empty cell it is to go to.", .id = ID_HELP_ROW},
    {.label = "It goes there only through empty cells, never diagonally.", .id = ID_HELP_ROW},
    {.label = "Five or more of one colour in a straight line come off:", .id = ID_HELP_ROW},
    {.label = "across, down or diagonally. Longer lines score more.", .id = ID_HELP_ROW},
    {.label = "A move that takes nothing off lets the next three fall.", .id = ID_HELP_ROW},
    {.label = "The game is over when the board is full.", .id = ID_HELP_ROW},
    {.label = NULL},
    {.label = "Keys: N new game, U or Backspace undo, Esc lets the ball go.", .id = ID_HELP_ROW},
};

/* The seven colours, as red, green and blue. */
static const uint8_t ball_rgb[KULKI_COLOURS][3] = {
    {226, 74, 74}, {240, 150, 50}, {236, 206, 62}, {88, 190, 96}, {46, 204, 180}, {72, 128, 230}, {164, 100, 220},
};

static int64_t milliseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ── where things stand ────────────────────────────────────────────────── */

static struct canvas_rect board_box(void) {
    return (struct canvas_rect){PAD, TOP + PAD, BOARD, BOARD};
}

static struct canvas_rect cell_box(uint32_t cell) {
    return (struct canvas_rect){PAD + (int32_t)(cell % KULKI_SIDE) * CELL, TOP + PAD + (int32_t)(cell / KULKI_SIDE) * CELL, CELL, CELL};
}

/* The cell under window point (x, y), or NO_CELL off the board. */
static uint32_t cell_at(int32_t x, int32_t y) {
    struct canvas_rect b = board_box();
    if (x < b.x || y < b.y || x >= b.x + b.w || y >= b.y + b.h) {
        return NO_CELL;
    }
    return (uint32_t)((y - b.y) / CELL) * KULKI_SIDE + (uint32_t)((x - b.x) / CELL);
}

/* ── the picture ───────────────────────────────────────────────────────── */

/* A ball of `colour` (1 .. KULKI_COLOURS) as a disc `size` across with its middle at (cx, cy), and a small light on it. */
static void draw_ball(int32_t cx, int32_t cy, int32_t size, uint8_t colour) {
    const uint8_t *rgb = ball_rgb[(colour - 1u) % KULKI_COLOURS];
    struct canvas_rect disc = {cx - size / 2, cy - size / 2, size, size};
    struct canvas_rect light = {cx - size / 4, cy - size / 4, size / 4, size / 4};
    canvas_round_rect(&s.win.canvas, disc, size / 2, canvas_rgba(rgb[0], rgb[1], rgb[2], 255));
    canvas_round_rect(&s.win.canvas, light, size / 8, canvas_rgba(255, 255, 255, 90));
}

/* The ball that stands in `cell` for the picture: none where the travelling ball left, and the travelling ball where it is now. */
static uint8_t ball_shown_in(uint32_t cell) {
    const struct travel *t = &s.travel;
    if (t->going && cell == t->way[0]) {
        return KULKI_EMPTY;
    }
    if (t->going && cell == t->way[t->at]) {
        return s.game.now.cell[t->way[0]];
    }
    return s.game.now.cell[cell];
}

/* Whether `cell` lies on the rest of the travelling ball's way. */
static bool on_the_way(uint32_t cell) {
    for (uint32_t i = s.travel.at + 1u; s.travel.going && i < s.travel.cells; i++) {
        if (s.travel.way[i] == cell) {
            return true;
        }
    }
    return false;
}

/* A cell's plate in the colour of what it is just now: refused, picked, or plain. */
static canvas_color plate_of(uint32_t cell) {
    if (cell == s.refused) {
        return REFUSAL;
    }
    return cell == s.picked ? ACCENT : look_field(110);
}

static void draw_cell(uint32_t cell) {
    struct canvas_rect box = cell_box(cell), plate = {box.x + 2, box.y + 2, CELL - 4, CELL - 4};
    uint8_t ball = ball_shown_in(cell);
    canvas_round_rect(&s.win.canvas, plate, 7, plate_of(cell));
    if (ball != KULKI_EMPTY) {
        draw_ball(box.x + CELL / 2, box.y + CELL / 2, CELL - 12, ball);
    } else if (on_the_way(cell)) {
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){box.x + CELL / 2 - 3, box.y + CELL / 2 - 3, 6, 6}, 3, look_grey());
    }
}

static void draw_board(void) {
    struct canvas_rect b = board_box();
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x - 4, b.y - 4, b.w + 8, b.h + 8}, 10, look_field(70));
    for (uint32_t cell = 0; cell < KULKI_CELLS; cell++) {
        draw_cell(cell);
    }
}

/* A name and under it its number, at row `y` of the side. */
static void draw_count(int32_t y, const char *name, uint32_t number) {
    char digits[16];
    snprintf(digits, sizeof digits, "%u", number);
    (void)canvas_text(&s.win.canvas, &s.font, SIDE_X, y, 13.0f, name, look_grey());
    (void)canvas_text(&s.win.canvas, &s.font, SIDE_X, y + 26, 22.0f, digits, look_ink());
}

static uint32_t best_shown(void) {
    return s.game.now.score > s.best ? s.game.now.score : s.best;
}

static void draw_side(void) {
    struct canvas *c = &s.win.canvas;
    int32_t y = TOP + PAD;
    (void)canvas_text(c, &s.font, SIDE_X, y + 24, 24.0f, "Kulki", look_ink());
    (void)canvas_text(c, &s.font, SIDE_X, y + 44, 13.0f, "five in a row", look_grey());
    draw_count(y + 84, "Score", s.game.now.score);
    draw_count(y + 150, "Best", best_shown());
    (void)canvas_text(c, &s.font, SIDE_X, y + 216, 13.0f, "Next", look_grey());
    for (uint32_t i = 0; i < KULKI_COMING; i++) {
        draw_ball(SIDE_X + 14 + (int32_t)i * 36, y + 242, 28, s.game.now.coming[i]);
    }
    (void)canvas_text(c, &s.font, SIDE_X, y + 300, 13.0f, s.note, look_ink());
}

/* The whole window under its tab, said as a list where the desktop takes one. */
static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIN_W, WIN_H - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        draw_board();
        draw_side();
        ui_menu_draw(&s.menu, &s.win.canvas);
        ui_popup_draw(&s.help, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── the game ──────────────────────────────────────────────────────────── */

static void say(const char *note) {
    snprintf(s.note, sizeof s.note, "%s", note);
}

/* A score above the best kept becomes the best, in the file too. */
static void keep_the_best(void) {
    if (s.game.now.score <= s.best) {
        return;
    }
    s.best = s.game.now.score;
    if (s.best_path[0] != '\0' && !scorefile_write(s.best_path, s.best)) {
        fprintf(stderr, "rio-kulki: the best score was not kept: %s\n", strerror(errno));
    }
}

/* A seed nobody chose: the clock and this program's number. */
static uint64_t a_fresh_seed(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return ((uint64_t)t.tv_sec << 30) ^ (uint64_t)t.tv_nsec ^ ((uint64_t)getpid() << 48);
}

static void let_go(void) {
    s.picked = s.refused = NO_CELL;
    s.travel.going = false;
}

static void new_game(void) {
    keep_the_best();
    kulki_new(&s.game, a_fresh_seed());
    let_go();
    say("");
}

static void undo(void) {
    bool undone = !s.travel.going && kulki_undo(&s.game);
    if (undone) {
        let_go();
    }
    say(undone ? "Taken back" : "Nothing to take back");
}

/* The travelling ball has arrived: the move is made, and the side says what came of it. */
static void land(void) {
    uint32_t before = s.game.now.score;
    enum kulki_moved moved = kulki_move(&s.game, s.travel.way[0], s.travel.way[s.travel.cells - 1u]);
    let_go();
    say("");
    if (moved == KULKI_SCORED) {
        snprintf(s.note, sizeof s.note, "A line: +%u", s.game.now.score - before);
    }
    if (s.game.now.over) {
        say("Game over");
        keep_the_best();
    }
}

/* The picked ball sent to `cell`, or the cell marked when there is no way there. */
static void send_the_ball(uint32_t cell) {
    s.travel.cells = kulki_way(&s.game.now, s.picked, cell, s.travel.way);
    if (s.travel.cells == 0) {
        s.refused = cell;
        s.refused_until = milliseconds() + REFUSED_MS;
        say("No way there");
        return;
    }
    s.travel.at = 0;
    s.travel.going = true;
    s.refused = NO_CELL;
    say("");
}

/* A press on the board: a ball is picked (or let go by a second press), an empty cell is where the picked ball goes. */
static void on_press(int32_t x, int32_t y) {
    uint32_t cell = cell_at(x, y);
    if (cell == NO_CELL || s.travel.going || s.game.now.over) {
        return;
    }
    if (s.game.now.cell[cell] != KULKI_EMPTY) {
        s.picked = cell == s.picked ? NO_CELL : cell;
        s.refused = NO_CELL;
        say("");
    } else if (s.picked != NO_CELL) {
        send_the_ball(cell);
    }
    draw();
}

/* ── events ────────────────────────────────────────────────────────────── */

static void show_how_to_play(void) {
    struct canvas_rect window = {0, TOP, WIN_W, WIN_H};
    ui_popup_open(&s.help, &s.font, how_to_play, sizeof how_to_play / sizeof how_to_play[0], window, PAD, TOP + PAD);
}

static void on_menu(uint32_t id) {
    switch (id) {
    case ID_NEW:
        new_game();
        break;
    case ID_UNDO:
        undo();
        break;
    case ID_CLOSE:
        s.closing = true;
        break;
    case ID_HOW:
        show_how_to_play();
        break;
    default:
        break;
    }
}

/* The pointer is the help's while it shows, then the menu bar's; a press neither took is the board's. */
static void on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0;
    struct ui_popup_result help = ui_popup_pointer(&s.help, ev->x, ev->y, ev->buttons);
    struct ui_menu_result menu = {false, false, 0};
    s.buttons = ev->buttons;
    if (!help.taken) {
        menu = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    }
    if (menu.chosen != 0) {
        on_menu(menu.chosen);
    }
    if (help.taken || menu.taken || menu.changed) {
        draw();
    } else if (pressed) {
        on_press(ev->x, ev->y);
    }
}

static void on_key(uint32_t keysym) {
    if (keysym == 'n' || keysym == 'N') {
        new_game();
    } else if (keysym == 'u' || keysym == 'U' || keysym == KEY_BACKSPACE) {
        undo();
    } else if (keysym == KEY_ESCAPE && !s.travel.going) {
        ui_popup_close(&s.help);
        let_go();
    } else {
        return;
    }
    draw();
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY && ev->down != 0) {
        on_key(ev->keysym);
    } else if (ev->kind == EV_LOOK) {
        draw();
    }
}

/* What time alone changes: the travelling ball goes one cell on (and lands at the last), and a refused cell's mark goes out. */
static void move_on(int64_t *stepped) {
    int64_t now = milliseconds();
    bool changed = false;
    if (s.travel.going && now - *stepped >= STEP_MS) {
        *stepped = now;
        s.travel.at++;
        if (s.travel.at + 1u >= s.travel.cells) {
            land();
        }
        changed = true;
    }
    if (s.refused != NO_CELL && now >= s.refused_until) {
        s.refused = NO_CELL;
        changed = true;
    }
    if (changed) {
        draw();
    }
}

/* How long to wait for an event: a step of the travelling ball, the life of a mark, or nothing in particular. */
static int wait_ms(void) {
    if (s.travel.going) {
        return STEP_MS;
    }
    return s.refused != NO_CELL ? REFUSED_MS / 7 : IDLE_MS;
}

static void run(void) {
    struct window_event ev;
    int64_t stepped = 0;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, wait_ms());
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        move_on(&stepped);
    }
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* The best score of the games before, from the player's file; none kept when there is no home to keep it in. */
static void read_the_best(void) {
    const char *home = getenv("HOME");
    if (scorefile_path(home != NULL ? home : "/root", "kulki", s.best_path, sizeof s.best_path)) {
        s.best = scorefile_read(s.best_path);
    }
}

int main(void) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-kulki: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Kulki") != 0) {
        fprintf(stderr, "rio-kulki: %s\n", strerror(errno));
        return 1;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    read_the_best();
    new_game();
    draw();
    run();
    keep_the_best();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
