/* rio-fields — Quokka Fields (plan E5.9): RIO's mine-clearing puzzle.
 *
 * A field of closed cells, some hiding a mine. A left press opens a cell;
 * the number on an open cell is the count of mines around it. A right press
 * plants or lifts a flag. A left press on a number whose flags are all
 * planted opens the rest around it. The first opening is never a mine. The
 * best time of each of the three sizes is kept in
 * ~/.config/rio/games/fields-times.
 *
 *   rio-fields
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "canvas.h"
#include "effects.h"
#include "fields.h"
#include "gamekit.h"
#include "gameshell.h"
#include "look.h"

#define ROOM_W 704
#define ROOM_H 500
#define CELL_MOST 40
#define TIMES_FILE "fields-times"
#define PATH_ROOM 256
#define ID_SIZE 10u /* and the two after it: the three sizes */

static struct {
    struct fields field;
    uint32_t size;       /* which of the three */
    struct gamekit_random random;
    int64_t started_ms;  /* the first opening */
    uint32_t seconds;    /* the clock, stopped when the game is over */
    uint32_t best[FIELDS_SIZES];
    bool new_best;       /* this game's time became its size's best */
} g;

static char size_label[FIELDS_SIZES][48];
static struct ui_menu_item game_items[] = {
    {"New field", GAMESHELL_ID_NEW, false},
    {NULL, 0, false},
    {size_label[0], ID_SIZE, false},
    {size_label[1], ID_SIZE + 1, false},
    {size_label[2], ID_SIZE + 2, false},
    {NULL, 0, false},
    {"Close", GAMESHELL_ID_CLOSE, false},
};
static struct ui_menu_title menus[2];

static const char *const how_to_play[] = {
    "Some cells of the field hide a mine. Open all the others.",
    "Left press: open a cell. The first one is never a mine.",
    "A number says how many of the cells around it hide a mine.",
    "Right press: plant a flag where a mine must be, or lift it.",
    "Left press on a number with all its flags planted:",
    "the rest of the cells around it open at once.",
    "Opening a mine ends the game. The clock runs from the first cell.",
};

/* ── the best times' file ─────────────────────────────────────────────── */

/* The folder the times are kept in, made if it is not there:
 * ~/.config/rio/games, each part in turn. */
static void times_folder(char folder[PATH_ROOM]) {
    static const char *const parts[] = {"/.config", "/rio", "/games"};
    const char *home = getenv("HOME");
    size_t n = (size_t)snprintf(folder, PATH_ROOM - 64, "%s", home != NULL && home[0] == '/' ? home : "/root");
    n = n < PATH_ROOM - 64 ? n : PATH_ROOM - 65;
    for (uint32_t i = 0; i < 3; i++) {
        n += (size_t)snprintf(folder + n, PATH_ROOM - n, "%s", parts[i]);
        (void)mkdir(folder, 0755);
    }
}

static void load_the_best_times(void) {
    char folder[PATH_ROOM], path[PATH_ROOM + 32], text[1024] = "";
    ssize_t n = -1;
    int fd;
    times_folder(folder);
    snprintf(path, sizeof path, "%s/%s", folder, TIMES_FILE);
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd >= 0) {
        n = read(fd, text, sizeof text);
        close(fd);
    }
    fields_times_parse(text, n > 0 ? (size_t)n : 0, g.best);
}

/* The text written whole to a file of this name; false when it could not be. */
static bool write_whole(const char *path, const char *text, size_t n) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    bool ok = fd >= 0 && write(fd, text, n) == (ssize_t)n && fsync(fd) == 0;
    if (fd >= 0) {
        close(fd);
    }
    return ok;
}

/* The best times written beside the file and put in its place in one step,
 * so that the file is the old one or the new one and never half of either. */
static void save_the_best_times(void) {
    char folder[PATH_ROOM], path[PATH_ROOM + 32], beside[PATH_ROOM + 40], text[FIELDS_TIMES_TEXT];
    size_t n = fields_times_format(g.best, text);
    times_folder(folder);
    snprintf(path, sizeof path, "%s/%s", folder, TIMES_FILE);
    snprintf(beside, sizeof beside, "%s.new", path);
    if (!write_whole(beside, text, n) || rename(beside, path) != 0) {
        (void)unlink(beside);
    }
}

/* ── the game ─────────────────────────────────────────────────────────── */

static void mark_the_size(void) {
    for (uint32_t i = 0; i < FIELDS_SIZES; i++) {
        game_items[2u + i].checked = i == g.size;
    }
}

static void new_field(void) {
    const struct fields_size *size = fields_size(g.size);
    (void)fields_new(&g.field, size->cols, size->rows, size->mines);
    g.seconds = 0, g.started_ms = 0, g.new_best = false;
    mark_the_size();
}

/* The clock as it stands: from the first opening to now, while the game runs. */
static uint32_t seconds_played(int64_t now_ms) {
    int64_t seconds = (now_ms - g.started_ms) / 1000;
    return seconds > (int64_t)FIELDS_TIME_MOST ? FIELDS_TIME_MOST : (uint32_t)(seconds < 0 ? 0 : seconds);
}

/* What follows a move: the clock starts with the first opening and stops
 * with the game, and a field cleared faster than ever is written down. */
static void after_a_move(enum fields_state before) {
    int64_t now = gameshell_now_ms();
    if (before == FIELDS_READY && g.field.state != FIELDS_READY) {
        g.started_ms = now;
    }
    if (before != FIELDS_PLAYING && before != FIELDS_READY) {
        return;
    }
    if (g.field.state == FIELDS_CLEARED || g.field.state == FIELDS_LOST) {
        g.seconds = seconds_played(now);
    }
    if (g.field.state == FIELDS_CLEARED && fields_times_better(g.best[g.size], g.seconds)) {
        g.best[g.size] = g.seconds == 0 ? 1u : g.seconds;
        g.new_best = true;
        save_the_best_times();
    }
}

static struct gamekit_grid board(void) {
    struct canvas_rect under = gameshell_under_the_strip(gameshell_room(ROOM_W, ROOM_H));
    return gamekit_grid_fit(under, g.field.cols, g.field.rows, CELL_MOST);
}

static void on_press(int32_t x, int32_t y, bool right) {
    struct gamekit_grid grid = board();
    enum fields_state before = g.field.state;
    int32_t col = 0, row = 0;
    if (!gamekit_grid_at(&grid, x, y, &col, &row)) {
        return;
    }
    if (right) {
        fields_flag(&g.field, col, row);
    } else if (g.field.cell[row * g.field.cols + col].open) {
        fields_open_around(&g.field, col, row);
    } else {
        fields_open(&g.field, col, row, &g.random);
    }
    after_a_move(before);
}

static void on_item(uint32_t id) {
    if (id >= ID_SIZE && id < ID_SIZE + FIELDS_SIZES) {
        g.size = id - ID_SIZE;
    }
    new_field();
}

static bool on_tick(int64_t now_ms) {
    uint32_t seconds = g.field.state == FIELDS_PLAYING ? seconds_played(now_ms) : g.seconds;
    bool changed = seconds != g.seconds;
    g.seconds = seconds;
    return changed;
}

/* ── the picture ──────────────────────────────────────────────────────── */

/* A number's colour by its count: eight inks that read on light and on dark glass. */
static canvas_color ink_of(uint32_t near) {
    static const uint8_t ink[FIELDS_AROUND][3] = {{0, 150, 136}, {126, 87, 194}, {226, 122, 0}, {214, 48, 110},
                                                  {30, 136, 229}, {120, 144, 30}, {160, 100, 70}, {120, 130, 140}};
    const uint8_t *c = ink[(near - 1u) % FIELDS_AROUND];
    return canvas_rgba(c[0], c[1], c[2], 255);
}

static void draw_the_number(struct canvas *c, const struct canvas_font *font, struct canvas_rect cell, uint32_t near) {
    char digit[2] = {(char)('0' + near), '\0'};
    float px = (float)cell.h * 0.58f;
    int32_t x = cell.x + (cell.w - canvas_text_width(font, px, digit)) / 2;
    (void)canvas_text(c, font, x, cell.y + cell.h / 2 + (int32_t)(px * 0.36f), px, digit, ink_of(near));
}

/* A flag: a pole on a foot, and a pennant flying from its top. */
static void draw_the_flag(struct canvas *c, struct canvas_rect cell) {
    float pole = (float)cell.x + (float)cell.w * 0.40f, top = (float)cell.y + (float)cell.h * 0.20f;
    const float pennant[6] = {pole, top, pole, top + (float)cell.h * 0.34f, pole + (float)cell.w * 0.36f, top + (float)cell.h * 0.17f};
    canvas_fill_over(c, (struct canvas_rect){(int32_t)pole - 1, (int32_t)top, 2, cell.h * 6 / 10}, look_ink());
    canvas_fill_over(c, (struct canvas_rect){(int32_t)pole - cell.w / 6, cell.y + cell.h * 8 / 10 - 1, cell.w / 3, 2}, look_ink());
    canvas_triangle(c, pennant, canvas_rgba(240, 98, 80, 255));
}

/* A mine: a dark glassy burr with a glint. */
static void draw_the_mine(struct canvas *c, struct canvas_rect cell) {
    struct canvas_rect glint = {cell.x - cell.w / 10, cell.y - cell.h / 10, cell.w, cell.h};
    gamekit_disc(c, cell, cell.w / 4, canvas_rgba(52, 58, 72, 255), canvas_rgba(24, 28, 38, 255));
    gamekit_dot(c, glint, cell.w / 9 + 1, canvas_rgba(255, 255, 255, 170));
}

/* A cell's plate: raised while closed, faint once open, red where the game
 * was lost: under the mine opened and under a flag that marked no mine. */
static canvas_color plate_of(const struct fields_cell *cell, bool struck, bool lost) {
    if (struck || (lost && cell->flag && !cell->mine)) {
        return canvas_rgba(240, 98, 80, 200);
    }
    return cell->open ? look_field(64) : look_field(215);
}

static void draw_the_cell(struct canvas *c, const struct canvas_font *font, const struct gamekit_grid *grid, int32_t at) {
    const struct fields_cell *cell = &g.field.cell[at];
    struct canvas_rect box = gamekit_grid_cell(grid, at % g.field.cols, at / g.field.cols);
    bool lost = g.field.state == FIELDS_LOST;
    gamekit_tile(c, box, plate_of(cell, at == g.field.struck, lost));
    if (cell->flag) {
        draw_the_flag(c, box);
    } else if (cell->mine && (lost || g.field.state == FIELDS_CLEARED)) {
        draw_the_mine(c, box);
    } else if (cell->open && cell->near != 0) {
        draw_the_number(c, font, box, cell->near);
    }
}

/* What the strip says at its left: the mines left to find, or how the game ended. */
static void say_the_game(char *text, size_t room) {
    char clock[FIELDS_CLOCK];
    fields_clock(g.seconds, clock);
    if (g.field.state == FIELDS_CLEARED) {
        snprintf(text, room, g.new_best ? "Field cleared in %s: a new best time!" : "Field cleared in %s.", clock);
    } else if (g.field.state == FIELDS_LOST) {
        snprintf(text, room, "That was a mine. Game, New field starts again.");
    } else {
        snprintf(text, room, "%s: %d mines left", fields_size(g.size)->name, (int)fields_mines_left(&g.field));
    }
}

/* And at its right: the clock, and this size's best time. */
static void say_the_times(char *text, size_t room) {
    char clock[FIELDS_CLOCK], best[FIELDS_CLOCK];
    fields_clock(g.seconds, clock);
    fields_clock(g.best[g.size], best);
    snprintf(text, room, "Time %s    Best %s", clock, g.best[g.size] != 0 ? best : "none yet");
}

static void draw(struct canvas *c, const struct canvas_font *font, struct canvas_rect room) {
    struct gamekit_grid grid = board();
    char left[96], right[64];
    say_the_game(left, sizeof left);
    say_the_times(right, sizeof right);
    gamekit_status(c, font, gameshell_strip(room), left, right);
    for (int32_t at = 0; at < g.field.cols * g.field.rows; at++) {
        draw_the_cell(c, font, &grid, at);
    }
}

/* The sizes' names in the menu, with what each is: "Paddock (10 x 8, 10 mines)". */
static void name_the_sizes(void) {
    for (uint32_t i = 0; i < FIELDS_SIZES; i++) {
        const struct fields_size *size = fields_size(i);
        snprintf(size_label[i], sizeof size_label[i], "%s (%d x %d, %d mines)", size->name, (int)size->cols, (int)size->rows,
                 (int)size->mines);
    }
}

int main(void) {
    static const struct gameshell_game game = {
        .program = "rio-fields", .title = "Quokka Fields", .width = ROOM_W, .height = ROOM_H, .menu = menus, .menus = 2,
        .help = how_to_play, .help_lines = sizeof how_to_play / sizeof how_to_play[0],
        .draw = draw, .chosen = on_item, .pressed = on_press, .tick = on_tick,
    };
    name_the_sizes();
    menus[0] = (struct ui_menu_title){"Game", game_items, sizeof game_items / sizeof game_items[0]};
    menus[1] = gameshell_help_menu();
    gamekit_random_from_system(&g.random);
    load_the_best_times();
    new_field();
    return gameshell_run(&game);
}
