/* rio-riskybirds — Risky Birds (plan E5.9): RIO's arcade game of a flock
 * crossing the water at dusk, on the native toolkit.
 *
 * The lead bird is steered up and down with the arrow keys (or W and S, or
 * by holding the pointer's button above or below it); the simulation is
 * src/riskybirds.h and this file is the window. The game is stepped thirty
 * times a second by the clock, whatever the frame rate; a picture is made
 * only after a step, only of the field, and the line under it only when its
 * words change. Everything is drawn with the canvas's shapes in the look's
 * colours: the sky is the window's own glass.
 *
 *   rio-riskybirds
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
#include "look.h"
#include "riskybirds.h"
#include "scorefile.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"

#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define FIELD_W (RISKYBIRDS_WIDTH / 256)
#define FIELD_H (RISKYBIRDS_HEIGHT / 256)
#define LINE_H 34 /* the line under the field: the score, the best, the flock */
#define WIN_W FIELD_W
#define WIN_H (TOP + FIELD_H + LINE_H)
#define IDLE_MS 250
#define NEAR_PX 6 /* the pointer this close to the leader's height steers nowhere */
#define ACCENT canvas_rgba(46, 204, 180, 255)
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_UP 0xff52u
#define KEY_DOWN 0xff54u

enum { ID_NEW = 1, ID_PAUSE, ID_CLOSE, ID_HOW, ID_HELP_ROW };

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup help;
    struct riskybirds run;
    int64_t owed_us;        /* time not yet made into steps */
    bool up, down;          /* the steering keys, as they are held */
    uint32_t buttons;       /* the pointer's, at the last event */
    int32_t pointer_y;
    uint32_t best;          /* the best score of the runs before this one */
    char best_path[SCOREFILE_PATH];
    char line_shown[96];    /* the words under the field, as they were last drawn */
    bool closing;
} s;

static struct ui_menu_item game_items[] = {{"New", ID_NEW, false}, {"Pause", ID_PAUSE, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item help_items[] = {{"How to play", ID_HOW, false}};
static struct ui_menu_title titles[] = {{"Game", game_items, 4}, {"Help", help_items, 1}};

/* How to play, as the rows of a popup: a press anywhere shuts it. */
static const struct ui_popup_item how_to_play[] = {
    {.label = "Steer the lead bird: Up and Down (or W and S), or hold the", .id = ID_HELP_ROW},
    {.label = "pointer's button above or below it. Left alone it sinks.", .id = ID_HELP_ROW},
    {.label = "The flock flies your path a moment later. Swells keep rising", .id = ID_HELP_ROW},
    {.label = "as they come; reeds stand still; bands of wind push you.", .id = ID_HELP_ROW},
    {.label = "A follower that touches one is lost. You: the flight is over.", .id = ID_HELP_ROW},
    {.label = "Above the faint line nothing reaches you, and nothing scores.", .id = ID_HELP_ROW},
    {.label = "Below it every bird multiplies the score. Skimming the water", .id = ID_HELP_ROW},
    {.label = "counts twice and gathers speed. Pass close to strays: they join.", .id = ID_HELP_ROW},
    {.label = NULL},
    {.label = "Keys: Space starts and flies on, P pauses, N is a new flight.", .id = ID_HELP_ROW},
};

static int64_t microseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* ── the picture ───────────────────────────────────────────────────────── */

static struct canvas_rect field_box(void) {
    return (struct canvas_rect){0, TOP, FIELD_W, FIELD_H};
}

/* A length of the simulation's as the window's x, and a height as its y. */
static float window_x(int32_t x) {
    return (float)x / 256.0f;
}

static float window_y(int32_t y) {
    return (float)TOP + (float)y / 256.0f;
}

/* A bird flying to the right with its middle at (x, y): a body, and a wing that is up or down. */
static void draw_bird(float x, float y, bool wing_up, canvas_color colour) {
    const float body[6] = {x + 9.0f, y, x - 7.0f, y - 3.0f, x - 7.0f, y + 3.0f};
    const float wing[6] = {x + 2.0f, y, x - 5.0f, y, x - 3.0f, y + (wing_up ? -8.0f : 7.0f)};
    canvas_triangle(&s.win.canvas, body, colour);
    canvas_triangle(&s.win.canvas, wing, colour);
}

/* Whether bird number `which` of the picture has its wing up just now: they beat in turn. */
static bool wing_up(uint32_t which) {
    return ((s.run.ticks / 4u + which) & 1u) != 0;
}

static void draw_wave(const struct riskybirds_thing *t) {
    const float water = window_y(RISKYBIRDS_WATER), left = window_x(t->x), right = window_x(t->x + t->width);
    const float swell[6] = {left, water, (left + right) / 2.0f, window_y(RISKYBIRDS_WATER - t->height), right, water};
    canvas_triangle(&s.win.canvas, swell, look_grey());
}

/* A reed: its stalk out of the water and a head on it. */
static void draw_reed(const struct riskybirds_thing *t) {
    int32_t x = t->x / 256, w = t->width / 256, top = TOP + (RISKYBIRDS_WATER - t->height) / 256;
    canvas_fill_over(&s.win.canvas, (struct canvas_rect){x + w / 2 - 1, top, 2, t->height / 256}, look_ink());
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){x, top, w, 18}, w / 2, look_ink());
}

/* A band of wind, with marks that point the way it pushes. */
static void draw_gust(const struct riskybirds_thing *t) {
    struct canvas_rect band = {t->x / 256, TOP + t->y / 256, t->width / 256, t->height / 256};
    float middle = (float)band.y + (float)band.h / 2.0f, tip = t->push < 0 ? -7.0f : 7.0f;
    canvas_round_rect(&s.win.canvas, band, 12, look_field(60));
    for (int32_t x = band.x + 24; x < band.x + band.w - 12; x += 48) {
        const float mark[6] = {(float)x - 7.0f, middle - tip, (float)x + 7.0f, middle - tip, (float)x, middle + tip};
        canvas_triangle(&s.win.canvas, mark, look_grey());
    }
}

static void draw_thing(const struct riskybirds_thing *t, uint32_t which) {
    switch (t->kind) {
    case RISKYBIRDS_WAVE:
        draw_wave(t);
        break;
    case RISKYBIRDS_REED:
        draw_reed(t);
        break;
    case RISKYBIRDS_GUST:
        draw_gust(t);
        break;
    case RISKYBIRDS_STRAY:
        draw_bird(window_x(t->x), window_y(t->y), wing_up(which), look_grey());
        break;
    default:
        break;
    }
}

/* The water, the skimming air over it (lit while the leader skims), and the faint line under the haven. */
static void draw_the_water(void) {
    struct canvas *c = &s.win.canvas;
    int32_t water = TOP + RISKYBIRDS_WATER / 256, skim = TOP + RISKYBIRDS_SKIM / 256;
    canvas_fill_over(c, (struct canvas_rect){0, TOP + RISKYBIRDS_HAVEN / 256, FIELD_W, 1}, look_field(90));
    canvas_fill_over(c, (struct canvas_rect){0, skim, FIELD_W, water - skim}, s.run.skimming ? canvas_rgba(46, 204, 180, 40) : look_field(30));
    canvas_fill_over(c, (struct canvas_rect){0, water, FIELD_W, TOP + FIELD_H - water}, look_field(150));
}

static void draw_the_flock(void) {
    for (uint32_t i = s.run.followers; i-- > 0;) {
        struct riskybirds_point at = riskybirds_follower(&s.run, i);
        draw_bird(window_x(at.x), window_y(at.y), wing_up(i), look_ink());
    }
    draw_bird(window_x(RISKYBIRDS_LEADER_X), window_y(s.run.y), wing_up(RISKYBIRDS_FLOCK_MOST), ACCENT);
}

/* What the field says over its picture when the flight is not going on, or NULL. */
static const char *words_over_the_field(void) {
    if (s.run.over) {
        return "The leader is lost. Space starts a new flight.";
    }
    if (s.run.paused) {
        return s.run.ticks == 0 ? "Space to fly. Up and Down steer." : "Paused. Space or P flies on.";
    }
    return NULL;
}

static void draw_the_words(void) {
    const char *words = words_over_the_field();
    int32_t wide = words != NULL ? canvas_text_width(&s.font, 18.0f, words) : 0;
    struct canvas_rect plate = {(FIELD_W - wide) / 2 - 16, TOP + 30, wide + 32, 40};
    if (words != NULL) {
        canvas_round_rect(&s.win.canvas, plate, 12, look_field(220));
        (void)canvas_text(&s.win.canvas, &s.font, plate.x + 16, plate.y + 26, 18.0f, words, look_ink());
    }
}

/* The field's picture, whole: everything in it moves. */
static void draw_the_field(void) {
    canvas_fill(&s.win.canvas, field_box(), UI_PAPER);
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (s.run.thing[i].kind == RISKYBIRDS_GUST) {
            draw_gust(&s.run.thing[i]); /* the wind lies behind everything */
        }
    }
    draw_the_water();
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (s.run.thing[i].kind != RISKYBIRDS_GUST) {
            draw_thing(&s.run.thing[i], i);
        }
    }
    draw_the_flock();
    draw_the_words();
    ui_damage(&s.ui, &s.win, field_box());
}

static uint32_t best_shown(void) {
    return s.run.score > s.best ? s.run.score : s.best;
}

/* What the air the leader is in does to the score, in a word. */
static const char *the_air(void) {
    if (s.run.y < RISKYBIRDS_HAVEN) {
        return "resting: no score";
    }
    return s.run.skimming ? "skimming: twice" : "scoring";
}

/* The line under the field, drawn when its words are not the ones there (or `anyway`). */
static void draw_the_line(bool anyway) {
    struct canvas_rect line = {0, TOP + FIELD_H, WIN_W, LINE_H};
    char words[sizeof s.line_shown];
    snprintf(words, sizeof words, "Score %u     Best %u     Flock %u     %s", s.run.score, best_shown(), 1u + s.run.followers, the_air());
    if (!anyway && strcmp(words, s.line_shown) == 0) {
        return;
    }
    memcpy(s.line_shown, words, sizeof words);
    canvas_fill(&s.win.canvas, line, UI_PAPER);
    (void)canvas_text(&s.win.canvas, &s.font, 14, line.y + 22, 14.0f, words, look_ink());
    ui_damage(&s.ui, &s.win, line);
}

/* The whole window under its tab: for a new look, and for the menu and the help, which lie over the field. */
static void draw_everything(void) {
    canvas_fill(&s.win.canvas, (struct canvas_rect){0, UI_CONTENT_TOP, WIN_W, UI_MENU_HEIGHT}, UI_PAPER);
    draw_the_field();
    draw_the_line(true);
    ui_menu_draw(&s.menu, &s.win.canvas);
    ui_popup_draw(&s.help, &s.win.canvas);
    ui_damage(&s.ui, &s.win, (struct canvas_rect){0, UI_CONTENT_TOP, WIN_W, WIN_H - UI_CONTENT_TOP});
}

/* ── the flight ────────────────────────────────────────────────────────── */

/* A score above the best kept becomes the best, in the file too. */
static void keep_the_best(void) {
    if (s.run.score <= s.best) {
        return;
    }
    s.best = s.run.score;
    if (s.best_path[0] != '\0' && !scorefile_write(s.best_path, s.best)) {
        fprintf(stderr, "rio-riskybirds: the best score was not kept: %s\n", strerror(errno));
    }
}

/* A seed nobody chose: the clock and this program's number. */
static uint64_t a_fresh_seed(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return ((uint64_t)t.tv_sec << 30) ^ (uint64_t)t.tv_nsec ^ ((uint64_t)getpid() << 48);
}

/* A new flight, waiting for Space. */
static void new_flight(void) {
    keep_the_best();
    riskybirds_new(&s.run, a_fresh_seed());
    riskybirds_pause(&s.run, true);
    s.owed_us = 0;
}

/* Space: a flight that is over gives way to a new one, and a waiting one flies. */
static void fly_on(void) {
    if (s.run.over) {
        new_flight();
    }
    riskybirds_pause(&s.run, false);
}

static void pause_or_fly_on(void) {
    riskybirds_pause(&s.run, !s.run.paused);
}

/* Whether the simulation is being stepped: not over, not paused, and nothing lying over the field. */
static bool flying(void) {
    return !s.run.over && !s.run.paused && !ui_menu_is_open(&s.menu) && !s.help.open;
}

/* Where the player steers just now: the keys, or else the pointer held above or below the leader. */
static int32_t steer(void) {
    int32_t leader = TOP + s.run.y / 256;
    if (s.up != s.down) {
        return s.up ? -1 : 1;
    }
    if ((s.buttons & 1u) == 0 || s.pointer_y < TOP || s.pointer_y >= TOP + FIELD_H) {
        return 0;
    }
    return s.pointer_y < leader - NEAR_PX ? -1 : (s.pointer_y > leader + NEAR_PX ? 1 : 0);
}

/* The steps the clock owes since `*last` are made, and the picture after them; time that passes while nothing flies is let go. */
static void advance(int64_t *last) {
    int64_t now = microseconds(), elapsed = now - *last;
    uint32_t steps;
    *last = now;
    if (!flying()) {
        s.owed_us = 0;
        return;
    }
    steps = riskybirds_steps_due(&s.owed_us, elapsed);
    for (uint32_t i = 0; i < steps; i++) {
        riskybirds_step(&s.run, steer());
    }
    if (s.run.over) {
        keep_the_best();
    }
    if (steps != 0) {
        draw_the_field();
        draw_the_line(false);
    }
}

/* ── events ────────────────────────────────────────────────────────────── */

static void show_how_to_play(void) {
    struct canvas_rect window = {0, TOP, WIN_W, WIN_H};
    ui_popup_open(&s.help, &s.font, how_to_play, sizeof how_to_play / sizeof how_to_play[0], window, 20, TOP + 12);
}

static void on_menu(uint32_t id) {
    switch (id) {
    case ID_NEW:
        new_flight();
        break;
    case ID_PAUSE:
        pause_or_fly_on();
        break;
    case ID_CLOSE:
        s.closing = true;
        break;
    case ID_HOW:
        riskybirds_pause(&s.run, true);
        show_how_to_play();
        break;
    default:
        break;
    }
}

/* The pointer is the help's while it shows, then the menu bar's; what neither took steers (steer reads where it is). */
static void on_pointer(const struct window_event *ev) {
    struct ui_popup_result help = ui_popup_pointer(&s.help, ev->x, ev->y, ev->buttons);
    struct ui_menu_result menu = {false, false, 0};
    s.buttons = ev->buttons;
    s.pointer_y = ev->y;
    if (!help.taken) {
        menu = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    }
    if (menu.chosen != 0) {
        on_menu(menu.chosen);
    }
    if (help.taken || menu.taken || menu.changed) {
        s.buttons = 0; /* a press that was the menu's steers nothing */
        draw_everything();
    }
}

/* A steering key going down or up; false for any other key. */
static bool on_steering_key(uint32_t keysym, bool held) {
    if (keysym == KEY_UP || keysym == 'w' || keysym == 'W') {
        s.up = held;
    } else if (keysym == KEY_DOWN || keysym == 's' || keysym == 'S') {
        s.down = held;
    } else {
        return false;
    }
    return true;
}

/* A key pressed that is not a steering key: Space, P, N, Escape. */
static void on_command_key(uint32_t keysym) {
    if (keysym == ' ' || keysym == KEY_RETURN) {
        fly_on();
    } else if (keysym == 'p' || keysym == 'P') {
        pause_or_fly_on();
    } else if (keysym == 'n' || keysym == 'N') {
        new_flight();
    } else if (keysym == KEY_ESCAPE) {
        ui_popup_close(&s.help);
        ui_menu_close(&s.menu);
        riskybirds_pause(&s.run, true);
    } else {
        return;
    }
    draw_everything();
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY && !on_steering_key(ev->keysym, ev->down != 0) && ev->down != 0) {
        on_command_key(ev->keysym);
    } else if (ev->kind == EV_LOOK) {
        draw_everything();
    }
}

/* How long to wait for an event: until the next step is due while flying, else a while. */
static int wait_ms(void) {
    int64_t left_us = RISKYBIRDS_STEP_US - s.owed_us;
    if (!flying()) {
        return IDLE_MS;
    }
    return left_us > 1000 ? (int)(left_us / 1000) : 1;
}

static void run(void) {
    struct window_event ev;
    int64_t last = microseconds();
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, wait_ms());
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        advance(&last);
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

/* The best score of the flights before, from the player's file; none kept when there is no home to keep it in. */
static void read_the_best(void) {
    const char *home = getenv("HOME");
    if (scorefile_path(home != NULL ? home : "/root", "riskybirds", s.best_path, sizeof s.best_path)) {
        s.best = scorefile_read(s.best_path);
    }
}

int main(void) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-riskybirds: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Risky Birds") != 0) {
        fprintf(stderr, "rio-riskybirds: %s\n", strerror(errno));
        return 1;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    read_the_best();
    new_flight();
    draw_everything();
    run();
    keep_the_best();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
