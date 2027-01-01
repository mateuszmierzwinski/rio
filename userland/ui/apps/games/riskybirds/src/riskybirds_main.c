/* rio-riskybirds — Risky Birds (plan E5.9): RIO's arcade game of a flock
 * crossing the water in one night, on the native toolkit.
 *
 * The lead bird is steered up and down with the arrow keys (or W and S, or
 * by holding the pointer's button above or below it); the simulation is
 * src/riskybirds.h and this file is the window. The game is stepped thirty
 * times a second by the clock, whatever the frame rate; a picture is made
 * only after a step, only of the field, and the line under it only when its
 * words change. The field's picture is painting.h's (the stage's sky, the
 * scenery, the flock), the words over it are cards.h's, and the story's
 * opening is opening.h's: all of it the canvas's shapes, no bitmaps.
 *
 *   rio-riskybirds [-figures]
 *
 * -figures (or RISKYBIRDS_FIGURES in the environment) says on stderr, once a
 * second, the frames drawn, the drawing operations a frame and the time a
 * frame's drawing took.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "brush.h"
#include "canvas.h"
#include "cards.h"
#include "figures.h"
#include "look.h"
#include "lore.h"
#include "opening.h"
#include "painting.h"
#include "riskybirds.h"
#include "scene.h"
#include "scorefile.h"
#include "text.h"
#include "pads.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"

#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define FIELD_W PAINTING_W
#define FIELD_H PAINTING_H
#define LINE_H 34 /* the line under the field: the score, the best, the flock */
#define WIN_W FIELD_W
#define WIN_H (TOP + FIELD_H + LINE_H)
#define IDLE_MS 250
#define NEAR_PX 6 /* the pointer this close to the leader's height steers nowhere */
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_UP 0xff52u
#define KEY_DOWN 0xff54u

enum { ID_NEW = 1, ID_PAUSE, ID_CLOSE, ID_HOW, ID_STORY, ID_HELP_ROW };

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup help;
    struct riskybirds run;
    struct scene scene;     /* what the picture remembers of the flight */
    bool opening;           /* the story's opening is being shown */
    uint32_t opening_clock; /* steps into it */
    bool seen;              /* the opening was seen once: it does not come by itself again */
    char seen_path[SCOREFILE_PATH];
    bool figures_wanted;
    struct figures figures;
    int64_t owed_us;        /* time not yet made into steps */
    bool up, down;          /* the steering keys, as they are held */
    uint32_t buttons;       /* the pointer's, at the last event */
    int32_t pointer_y;
    uint32_t best;          /* the best score kept */
    uint32_t best_before;   /* the best score of the flights before this one */
    char best_path[SCOREFILE_PATH];
    char line_shown[96];    /* the words under the field, as they were last drawn */
    bool closing;
} s;

static struct ui_menu_item game_items[] = {{"New", ID_NEW, false}, {"Pause", ID_PAUSE, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item help_items[] = {{"How to play", ID_HOW, false}, {"The story", ID_STORY, false}};
static struct ui_menu_title titles[] = {{"Game", game_items, 4}, {"Help", help_items, 2}};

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

/* The field as a canvas of its own: the window's pixels from the field's first row down, and no further than its last. */
static struct canvas the_field(void) {
    struct canvas field = s.win.canvas;
    field.px += (int64_t)TOP * field.stride;
    field.height = FIELD_H;
    return field;
}

/* What the field says over its picture when the flight is not going on, or NULL. */
static const char *words_over_the_field(void) {
    if (s.run.over || !s.run.paused) {
        return NULL;
    }
    return s.run.ticks == 0 ? "Space to fly. Up and Down steer." : "Paused. Space or P flies on.";
}

/* The words over a flight's picture: the game's name before the first step, the stage's line, a plate, the end's card. */
static void draw_the_cards(struct canvas *field) {
    const struct cards_end end = {.run = &s.run, .scene = &s.scene, .best = s.best_before};
    const char *words = words_over_the_field();
    if (s.run.ticks == 0) {
        cards_title(field, &s.font);
    } else if (!s.run.over) {
        cards_stage_line(field, &s.font, s.run.ticks); /* the end's card stands where the line would */
    }
    if (words != NULL) {
        cards_plate(field, &s.font, words);
    }
    cards_flight_end(field, &s.font, &end);
}

/* The field's picture, whole: everything in it moves. The opening's while that is shown. */
static void draw_the_field(void) {
    struct canvas field = the_field();
    uint64_t operations = brush_operations();
    int64_t began = microseconds();
    if (s.opening) {
        opening_paint(&field, &s.font, s.opening_clock);
    } else {
        painting_field(&field, &s.run, &s.scene);
        draw_the_cards(&field);
    }
    figures_frame(&s.figures, brush_operations() - operations, microseconds() - began);
    ui_damage(&s.ui, &s.win, field_box());
}

static uint32_t best_shown(void) {
    return s.scene.shown_score > s.best ? s.scene.shown_score : s.best;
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
    const char *stage = lore_stage_name(lore_stage_at(s.run.ticks));
    snprintf(words, sizeof words, "Score %u     Best %u     Flock %u     %s", s.scene.shown_score, best_shown(),
             1u + s.run.followers, the_air());
    if (!anyway && strcmp(words, s.line_shown) == 0) {
        return;
    }
    memcpy(s.line_shown, words, sizeof words);
    canvas_fill(&s.win.canvas, line, UI_PAPER);
    (void)canvas_text(&s.win.canvas, &s.font, 14, line.y + 22, 14.0f, words, look_ink());
    (void)canvas_text(&s.win.canvas, &s.font, WIN_W - 14 - canvas_text_width(&s.font, 14.0f, stage), line.y + 22, 14.0f, stage,
                      look_grey());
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
    s.best_before = s.best;
    riskybirds_new(&s.run, a_fresh_seed());
    riskybirds_pause(&s.run, true);
    scene_new(&s.scene, a_fresh_seed());
    s.owed_us = 0;
}

/* The opening begins: from the Help menu, or by itself before the first flight of all. */
static void begin_the_opening(void) {
    riskybirds_pause(&s.run, true);
    s.opening = true;
    s.opening_clock = 0;
    s.owed_us = 0;
}

/* The opening is over or was left: that it was seen is kept beside the best score, so it does not come by itself again. */
static void end_the_opening(void) {
    s.opening = false;
    if (!s.seen && s.seen_path[0] != '\0' && !scorefile_write(s.seen_path, 1)) {
        fprintf(stderr, "rio-riskybirds: that the opening was seen was not kept: %s\n", strerror(errno));
    }
    s.seen = true;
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

/* Whether the picture is being stepped by the clock: nothing lies over the
 * field, and the opening is shown, or the flight goes on, or it has just
 * ended and what was lost is still falling. */
static bool moving(void) {
    if (ui_menu_is_open(&s.menu) || s.help.open) {
        return false;
    }
    return s.opening || scene_is_settling(&s.scene, &s.run) || (!s.run.over && !s.run.paused);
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

/* One step of whatever is moving: the opening's clock, the picture after a flight's end, or the flight and its scene. */
static void one_step(void) {
    struct riskybirds before = s.run;
    if (s.opening) {
        s.opening_clock++;
        if (opening_is_over(s.opening_clock)) {
            end_the_opening();
        }
    } else if (s.run.over) {
        scene_drift(&s.scene, &s.run);
    } else {
        riskybirds_step(&s.run, steer());
        scene_follow(&s.scene, &before, &s.run);
    }
}

/* The second's figures on stderr, when they were asked for. */
static void say_the_figures(int64_t elapsed) {
    char line[FIGURES_LINE];
    if (figures_due(&s.figures, elapsed, line) && s.figures_wanted) {
        fprintf(stderr, "rio-riskybirds: %s\n", line);
    }
}

/* The steps the clock owes since `*last` are made, and the picture after them; time that passes while nothing moves is let go. */
static void advance(int64_t *last) {
    int64_t now = microseconds(), elapsed = now - *last;
    uint32_t steps;
    *last = now;
    say_the_figures(elapsed);
    if (!moving()) {
        s.owed_us = 0;
        return;
    }
    steps = riskybirds_steps_due(&s.owed_us, elapsed);
    for (uint32_t i = 0; i < steps && moving(); i++) {
        one_step();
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
    case ID_STORY:
        begin_the_opening();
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
    } else if (s.opening && (ev->buttons & 1u) != 0 && ev->y >= TOP) {
        end_the_opening(); /* a press in the picture leaves the opening, as any key does */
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

/* A game controller moved: it plays as the keys do (the direction pad and the left stick are the arrows, A is
 * Space, B Escape, Start Return, Back P, X N). */
static void on_pad(const struct window_event *ev) {
    static struct pads_keys keys;
    struct pads_key_change change[PADS_KEYS];
    uint32_t count = pads_keys_changed(&keys, ev, change);
    for (uint32_t i = 0; i < count; i++) {
        if (!on_steering_key(change[i].keysym, change[i].down) && change[i].down) {
            on_command_key(change[i].keysym);
        }
    }
}

/* A key while the opening is shown: any key going down leaves it, and does nothing else. */
static bool on_opening_key(const struct window_event *ev) {
    if (!s.opening || ev->kind != EV_KEY) {
        return false;
    }
    if (ev->down != 0) {
        end_the_opening();
        draw_everything();
    }
    return true;
}

static void on_event(const struct window_event *ev) {
    if (on_opening_key(ev)) {
        return;
    }
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY && !on_steering_key(ev->keysym, ev->down != 0) && ev->down != 0) {
        on_command_key(ev->keysym);
    } else if (ev->kind == EV_PAD) {
        on_pad(ev);
    } else if (ev->kind == EV_LOOK) {
        draw_everything();
    }
}

/* How long to wait for an event: until the next step is due while flying, else a while. */
static int wait_ms(void) {
    int64_t left_us = RISKYBIRDS_STEP_US - s.owed_us;
    if (!moving()) {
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

/* The best score of the flights before, and whether the opening was seen, from the player's files; neither is kept when there is no home to keep it in. */
static void read_what_was_kept(void) {
    const char *home = getenv("HOME");
    home = home != NULL ? home : "/root";
    if (scorefile_path(home, "riskybirds", s.best_path, sizeof s.best_path)) {
        s.best = scorefile_read(s.best_path);
    }
    if (scorefile_path(home, "riskybirdsseen", s.seen_path, sizeof s.seen_path)) {
        s.seen = scorefile_read(s.seen_path) != 0;
    }
}

/* The command line: -figures and nothing else. False, with how to call the program said, for anything else. */
static bool read_the_arguments(int argc, char **argv) {
    s.figures_wanted = getenv("RISKYBIRDS_FIGURES") != NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-figures") != 0) {
            fprintf(stderr, "usage: rio-riskybirds [-figures]\n  -figures  frames, drawing operations and drawing time, once a second on stderr\n");
            return false;
        }
        s.figures_wanted = true;
    }
    return true;
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!read_the_arguments(argc, argv)) {
        return 2;
    }
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-riskybirds: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Risky Birds") != 0) {
        fprintf(stderr, "rio-riskybirds: %s\n", strerror(errno));
        return 1;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    read_what_was_kept();
    new_flight();
    if (!s.seen) {
        begin_the_opening();
    }
    draw_everything();
    run();
    keep_the_best();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
