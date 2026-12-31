#define _GNU_SOURCE
#include "gameshell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gamekit.h"
#include "ui_popup.h"

#define FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define TICK_MS 100
#define LEFT_BUTTON 1u
#define RIGHT_BUTTON 4u
#define ID_HELP_SHUT 1u
#define HELP_ROWS (GAMESHELL_HELP_LINES + 2u) /* the lines, a rule, the row that shuts it */

static struct {
    const struct gameshell_game *game;
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup help;
    struct ui_popup_item help_row[HELP_ROWS];
    uint32_t help_rows;
    uint32_t buttons; /* the pointer's, at the last event */
    bool closing;     /* Close was chosen */
} shell;

/* ── who plays ────────────────────────────────────────────────────────── */

static struct ui_menu_item opponent_items[] = {
    {"New game", GAMESHELL_ID_NEW, false},
    {NULL, 0, false},
    {"Two players", GAMESHELL_ID_TWO_PLAYERS, false},
    {"Computer: easygoing", GAMESHELL_ID_STRENGTH, false},
    {"Computer: keen", GAMESHELL_ID_STRENGTH + 1, false},
    {"Computer: shrewd", GAMESHELL_ID_STRENGTH + 2, false},
    {NULL, 0, false},
    {"Close", GAMESHELL_ID_CLOSE, false},
};
static struct ui_menu_item help_items[] = {{"How to play", GAMESHELL_ID_HELP, false}};

#define COUNT(a) ((uint32_t)(sizeof(a) / sizeof(a)[0]))

void gameshell_opponent_mark(struct ui_menu_item *item, uint32_t items, const struct gameshell_opponent *o) {
    for (uint32_t i = 0; i < items; i++) {
        bool two = item[i].id == GAMESHELL_ID_TWO_PLAYERS && o->two_players;
        bool strength = item[i].id == GAMESHELL_ID_STRENGTH + o->strength && !o->two_players;
        item[i].checked = item[i].label != NULL && (two || strength);
    }
}

bool gameshell_opponent_choose(struct gameshell_opponent *o, uint32_t id) {
    if (id == GAMESHELL_ID_TWO_PLAYERS) {
        o->two_players = true;
        return true;
    }
    if (id < GAMESHELL_ID_STRENGTH || id >= GAMESHELL_ID_STRENGTH + GAMESHELL_STRENGTHS) {
        return false;
    }
    o->two_players = false;
    o->strength = id - GAMESHELL_ID_STRENGTH;
    return true;
}

bool gameshell_computer_is_due(const struct gameshell_opponent *o, bool second_to_move, int64_t since_ms, int64_t wait_ms) {
    return !o->two_players && second_to_move && since_ms >= wait_ms;
}

struct ui_menu_title gameshell_opponent_menu(const struct gameshell_opponent *o) {
    gameshell_opponent_mark(opponent_items, COUNT(opponent_items), o);
    return (struct ui_menu_title){"Game", opponent_items, COUNT(opponent_items)};
}

struct ui_menu_title gameshell_help_menu(void) {
    return (struct ui_menu_title){"Help", help_items, COUNT(help_items)};
}

/* ── the window ───────────────────────────────────────────────────────── */

int64_t gameshell_now_ms(void) {
    struct timespec t = {0, 0};
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

struct canvas_rect gameshell_room(int32_t width, int32_t height) {
    return (struct canvas_rect){0, GAMESHELL_TOP, width, height};
}

struct canvas_rect gameshell_strip(struct canvas_rect room) {
    return (struct canvas_rect){room.x + GAMESHELL_PAD, room.y + GAMESHELL_PAD, room.w - 2 * GAMESHELL_PAD, GAMESHELL_STRIP_H};
}

struct canvas_rect gameshell_under_the_strip(struct canvas_rect room) {
    int32_t taken = GAMESHELL_STRIP_H + 2 * GAMESHELL_PAD;
    return (struct canvas_rect){room.x + GAMESHELL_PAD, room.y + taken, room.w - 2 * GAMESHELL_PAD, room.h - taken - GAMESHELL_PAD};
}

struct gamekit_grid gameshell_board(void) {
    struct canvas_rect room = gameshell_room(GAMESHELL_BOARD_ROOM_W, GAMESHELL_BOARD_ROOM_H);
    return gamekit_grid_fit(gameshell_under_the_strip(room), GAMESHELL_BOARD_SIDE, GAMESHELL_BOARD_SIDE, GAMESHELL_BOARD_CELL);
}

/* The game, the menu over it, the sheet over both; then the change is
 * told. Said as a list where the desktop takes one (plan E2.17): a game
 * that draws what a list cannot hold is drawn once more as pixels. */
static void draw_everything(void) {
    struct canvas *c = &shell.win.canvas;
    struct canvas_rect all = {0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&shell.ui, &shell.win);
        canvas_fill(c, all, UI_PAPER);
        shell.game->draw(c, &shell.font, gameshell_room(shell.game->width, shell.game->height));
        ui_menu_draw(&shell.menu, c);
        ui_popup_draw(&shell.help, c);
    } while (!ui_draw_end(&shell.ui, &shell.win));
    ui_damage(&shell.ui, &shell.win, all);
}

/* The sheet's rows from the game's lines: words that cannot be chosen, and one row that shuts it. */
static void make_the_help(void) {
    uint32_t lines = shell.game->help_lines < GAMESHELL_HELP_LINES ? shell.game->help_lines : GAMESHELL_HELP_LINES;
    for (uint32_t i = 0; i < lines; i++) {
        shell.help_row[i] = (struct ui_popup_item){.label = shell.game->help[i], .disabled = true};
    }
    shell.help_row[lines] = (struct ui_popup_item){.label = NULL};
    shell.help_row[lines + 1u] = (struct ui_popup_item){.label = "Back to the game", .id = ID_HELP_SHUT};
    shell.help_rows = lines + 2u;
}

static void show_the_help(void) {
    struct canvas_rect window = {0, GAMESHELL_TOP, shell.win.canvas.width, shell.win.canvas.height};
    ui_popup_open(&shell.help, &shell.font, shell.help_row, shell.help_rows, window, 16, GAMESHELL_TOP + 8);
}

/* A menu item: the shell's own two, or the game's. */
static void on_item(uint32_t id) {
    if (id == GAMESHELL_ID_CLOSE) {
        shell.closing = true;
    } else if (id == GAMESHELL_ID_HELP) {
        show_the_help();
    } else {
        shell.game->chosen(id);
    }
}

/* The event given to the open sheet, then to the menu bar: true when one of them took it. */
static bool sheet_or_menu_took(const struct window_event *ev) {
    struct ui_menu_result m;
    if (shell.help.open) {
        (void)ui_popup_pointer(&shell.help, ev->x, ev->y, ev->buttons);
        return true;
    }
    m = ui_menu_pointer(&shell.menu, ev->x, ev->y, ev->buttons);
    if (m.chosen != 0) {
        on_item(m.chosen);
    }
    return m.taken || m.changed;
}

/* The pointer is the sheet's and the menu's first; a press they did not take is the game's. */
static void on_pointer(const struct window_event *ev) {
    bool left = gamekit_pressed(ev->buttons, shell.buttons, LEFT_BUTTON);
    bool right = gamekit_pressed(ev->buttons, shell.buttons, RIGHT_BUTTON);
    shell.buttons = ev->buttons;
    if (sheet_or_menu_took(ev)) {
        draw_everything();
    } else if (left || right) {
        shell.game->pressed(ev->x, ev->y, right && !left);
        draw_everything();
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_LOOK) {
        draw_everything();
    }
}

/* Events until the window is closed; between them the game's clock, which
 * waits while the menu or the sheet lies over the game. */
static void run(void) {
    struct window_event ev;
    while (!shell.closing) {
        int got = ui_next_event(&shell.ui, &ev, TICK_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (!shell.help.open && !ui_menu_is_open(&shell.menu) && shell.game->tick(gameshell_now_ms())) {
            draw_everything();
        }
    }
}

/* The system's font read and loaded: only that one is ever given to the rasteriser. */
static bool load_the_font(void) {
    FILE *file = fopen(FONT, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (shell.font_bytes = malloc((size_t)n)) != NULL &&
              fread(shell.font_bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(&shell.font, shell.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok && canvas_font_is(&shell.font, FONT);
}

static bool open_the_window(void) {
    const struct gameshell_game *g = shell.game;
    return ui_connect(&shell.ui) == 0 &&
           ui_window_open(&shell.ui, &shell.win, g->width, GAMESHELL_TOP + g->height, g->title) == 0;
}

int gameshell_run(const struct gameshell_game *game) {
    shell.game = game;
    if (!load_the_font()) {
        fprintf(stderr, "%s: no font\n", game->program);
        return 1;
    }
    if (!open_the_window()) {
        fprintf(stderr, "%s: %s\n", game->program, strerror(errno));
        return 1;
    }
    ui_menu_init(&shell.menu, &shell.font, UI_CONTENT_TOP, game->menu, game->menus);
    make_the_help();
    draw_everything();
    run();
    ui_window_close(&shell.ui, &shell.win);
    ui_disconnect(&shell.ui);
    return 0;
}
