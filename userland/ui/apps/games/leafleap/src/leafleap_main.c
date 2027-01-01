/* rio-leafleap — Leafleap (plan E5.23; Matt, 2026-12-30: a climbing game
 * "driven by camera so that kids can move"): RIO's own game of Kip the
 * quokka hopping up a giant beanstalk, steered by the player's body in
 * front of the camera.
 *
 * The rules are src/leafleap.h, the picture src/painting.h, and the
 * player's moves come from the games' motion kit (../motion): its reader
 * has a thread of its own, and this loop only looks at what it last made,
 * so the game never waits for the camera. With no camera, or with one that
 * another program holds, the game says so and is played with the keys,
 * which always work. Nothing from the camera is kept or sent: the game
 * gets the moves and a one-bit outline, and shows the outline in a corner.
 *
 * The climb is stepped thirty times a second by the clock; a picture is
 * made after a step, of the field, and the line under it only when its
 * words change.
 *
 *   rio-leafleap [-figures] [-nocamera] [-auto] [-seed N]
 *
 * -figures (or LEAFLEAP_FIGURES in the environment) says on stderr, once a
 * second: frames a second, the time a frame's drawing took, the camera's
 * pictures a second and the kit's time for one. -nocamera plays with the
 * keys alone and never opens the camera. -auto lets the game play itself
 * (a soak test). -seed N grows the same beanstalks each time.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "canvas.h"
#include "cards.h"
#include "figures.h"
#include "leafleap.h"
#include "look.h"
#include "motion_camera.h"
#include "painting.h"
#include "pilot.h"
#include "scorefile.h"
#include "steer.h"
#include "text.h"
#include "pads.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"
#include "weather.h"

#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define FIELD_W PAINTING_W
#define FIELD_H PAINTING_H
#define LINE_H 34 /* the line under the field: the leaf reached, the best, the stage */
#define WIN_W FIELD_W
#define WIN_H (TOP + FIELD_H + LINE_H)
#define IDLE_MS 250
#define AGAIN_AFTER (CARDS_END_AFTER + 10u) /* steps after a climb's end before a jump begins the next: the card is seen */
#define AUTO_AGAIN_AFTER 90u                /* and before the game that plays itself begins it */
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u

enum { ID_NEW = 1, ID_PAUSE, ID_CLOSE, ID_HOW, ID_HELP_ROW };

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup help;
    struct leafleap climb;
    struct steer steer;
    struct pilot pilot;
    struct motion_camera *camera;   /* the kit's reader; NULL with -nocamera */
    struct motion_camera_view view; /* what it last made, as of this pass of the loop */
    bool figures_wanted, no_camera, plays_itself, seeded;
    uint64_t seed;          /* the next climb's, when -seed gave one */
    struct figures figures;
    int64_t owed_us;        /* time not yet made into steps */
    uint32_t best;          /* the highest leaf kept */
    uint32_t best_before;   /* the highest of the climbs before this one */
    char best_path[SCOREFILE_PATH];
    char line_shown[96];    /* the words under the field, as they were last drawn */
    bool closing;
} s;

static struct ui_menu_item game_items[] = {{"New climb", ID_NEW, false}, {"Pause", ID_PAUSE, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item help_items[] = {{"How to play", ID_HOW, false}};
static struct ui_menu_title titles[] = {{"Game", game_items, 4}, {"Help", help_items, 1}};

/* How to play, as the rows of a popup: a press anywhere shuts it. */
static const struct ui_popup_item how_to_play[] = {
    {.label = "Stand back, so that the camera sees you down to the knees.", .id = ID_HELP_ROW},
    {.label = "Lean or step to a side: Kip runs that way.", .id = ID_HELP_ROW},
    {.label = "Jump: Kip hops. Jump high, or crouch first, for a big hop.", .id = ID_HELP_ROW},
    {.label = "Kip goes up through leaves and lands on them coming down.", .id = ID_HELP_ROW},
    {.label = "Pale leaves sway. Dry leaves drop. A pink bud tosses Kip up.", .id = ID_HELP_ROW},
    {.label = "Out of the picture below, Kip floats back to the meadow.", .id = ID_HELP_ROW},
    {.label = NULL},
    {.label = "Keys: the arrows run, Space hops (Down first: a big hop),", .id = ID_HELP_ROW},
    {.label = "P pauses, N is a new climb. The corner shows you as the game", .id = ID_HELP_ROW},
    {.label = "sees you; nothing from the camera is kept or sent.", .id = ID_HELP_ROW},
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

/* The words over the climb's picture: the name on the meadow, the leaf reached, what the camera needs, a pause, the end's card. */
static void draw_the_cards(struct canvas *field) {
    char words[STEER_WORDS];
    steer_words(&s.view, words);
    if (s.climb.reached == 0 && s.climb.standing == 0) {
        cards_title(field, &s.font);
    }
    cards_height(field, &s.font, s.climb.reached);
    cards_plate(field, &s.font, CARDS_TOP, s.plays_itself ? "The game is playing by itself." : words);
    if (s.climb.paused) {
        cards_plate(field, &s.font, CARDS_MIDDLE, "Paused. P or Space goes on.");
    }
    cards_end(field, &s.font, &s.climb, s.best_before);
}

/* The field's picture, whole: everything in it moves. */
static void draw_the_field(void) {
    struct canvas field = the_field();
    bool on = s.view.state == MOTION_CAMERA_ON;
    const struct painting_panel panel = {.outline = on ? s.view.outline : NULL, .vectors = on ? s.view.vectors : NULL, .reading = s.steer.reading,
                                         .steering = s.view.moves.ready};
    int64_t began = microseconds();
    painting_field(&field, &s.climb);
    painting_panel(&field, &panel);
    draw_the_cards(&field);
    figures_frame(&s.figures, microseconds() - began);
    ui_damage(&s.ui, &s.win, field_box());
}

static uint32_t best_shown(void) {
    return s.climb.reached > s.best ? s.climb.reached : s.best;
}

/* The line under the field, drawn when its words are not the ones there (or `anyway`). */
static void draw_the_line(bool anyway) {
    struct canvas_rect line = {0, TOP + FIELD_H, WIN_W, LINE_H};
    char words[sizeof s.line_shown];
    const char *stage = weather_stage_name(weather_stage_at(s.climb.foot / 256 + FIELD_H / 2));
    snprintf(words, sizeof words, "Leaf %u     Best %u", (unsigned)s.climb.reached, (unsigned)best_shown());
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

/* ── the climb ─────────────────────────────────────────────────────────── */

/* A height above the best kept becomes the best, in the file too. */
static void keep_the_best(void) {
    if (s.climb.reached <= s.best) {
        return;
    }
    s.best = s.climb.reached;
    if (s.best_path[0] != '\0' && !scorefile_write(s.best_path, s.best)) {
        fprintf(stderr, "rio-leafleap: the best climb was not kept: %s\n", strerror(errno));
    }
}

/* The next climb's seed: the one after the last when -seed gave one, else the clock and this program's number. */
static uint64_t next_seed(void) {
    struct timespec t;
    if (s.seeded) {
        return s.seed++;
    }
    clock_gettime(CLOCK_REALTIME, &t);
    return ((uint64_t)t.tv_sec << 30) ^ (uint64_t)t.tv_nsec ^ ((uint64_t)getpid() << 48);
}

static void new_climb(void) {
    keep_the_best();
    s.best_before = s.best;
    leafleap_new(&s.climb, next_seed());
    s.pilot = (struct pilot){0};
    s.owed_us = 0;
}

/* Whether the climb is being stepped by the clock: nothing lies over the field and it is not paused. */
static bool moving(void) {
    return !ui_menu_is_open(&s.menu) && !s.help.open && !s.climb.paused;
}

/* What is asked of the next step: the player's keys and moves, or the pilot's when the game plays itself. */
static struct leafleap_input what_is_asked(void) {
    const struct motion_moves *moves = s.view.state == MOTION_CAMERA_ON ? &s.view.moves : NULL;
    struct leafleap_input in = steer_step(&s.steer, moves);
    return s.plays_itself ? pilot_choose(&s.pilot, &s.climb) : in;
}

/* One step of the climb; after its end a jump begins the next one, once the card has been seen. */
static void one_step(void) {
    struct leafleap_input in = what_is_asked();
    bool again = s.plays_itself ? s.climb.over_steps >= AUTO_AGAIN_AFTER : in.jump && s.climb.over_steps >= AGAIN_AFTER;
    if (s.climb.over && again) {
        new_climb();
        return;
    }
    leafleap_step(&s.climb, &in);
    if (s.climb.over) {
        keep_the_best();
    }
}

/* The second's figures on stderr, when they were asked for. */
static void say_the_figures(int64_t elapsed) {
    const struct figures_camera camera = {.on = s.view.state == MOTION_CAMERA_ON, .pictures_a_second = s.view.pictures_a_second,
                                          .cost_us = s.view.cost_us};
    char line[FIGURES_LINE];
    if (figures_due(&s.figures, elapsed, &camera, line) && s.figures_wanted) {
        fprintf(stderr, "rio-leafleap: %s\n", line);
    }
}

/* The steps the clock owes since `*last` are made, and the picture after them; time that passes while nothing moves is let go. */
static void advance(int64_t *last) {
    int64_t now = microseconds(), elapsed = now - *last;
    uint32_t steps;
    *last = now;
    motion_camera_look(s.camera, &s.view);
    say_the_figures(elapsed);
    if (!moving()) {
        s.owed_us = 0;
        return;
    }
    steps = leafleap_steps_due(&s.owed_us, elapsed);
    for (uint32_t i = 0; i < steps && moving(); i++) {
        one_step();
    }
    if (steps != 0) {
        draw_the_field();
        draw_the_line(false);
    }
}

/* ── events ────────────────────────────────────────────────────────────── */

static void show_how_to_play(void) {
    struct canvas_rect window = {0, TOP, WIN_W, WIN_H};
    ui_popup_open(&s.help, &s.font, how_to_play, sizeof how_to_play / sizeof how_to_play[0], window, 14, TOP + 12);
}

static void on_menu(uint32_t id) {
    switch (id) {
    case ID_NEW:
        new_climb();
        break;
    case ID_PAUSE:
        leafleap_pause(&s.climb, !s.climb.paused);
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

/* The pointer is the help's while it shows, then the menu bar's; the game itself has no use for it. */
static void on_pointer(const struct window_event *ev) {
    struct ui_popup_result help = ui_popup_pointer(&s.help, ev->x, ev->y, ev->buttons);
    struct ui_menu_result menu = {false, false, 0};
    if (!help.taken) {
        menu = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    }
    if (menu.chosen != 0) {
        on_menu(menu.chosen);
    }
    if (help.taken || menu.taken || menu.changed) {
        draw_everything();
    }
}

/* A key that is held to steer, going down or up; false for any other key. */
static bool on_steering_key(uint32_t keysym, bool held) {
    if (keysym == KEY_LEFT || keysym == 'a' || keysym == 'A') {
        s.steer.keys.left = held;
    } else if (keysym == KEY_RIGHT || keysym == 'd' || keysym == 'D') {
        s.steer.keys.right = held;
    } else if (keysym == KEY_DOWN || keysym == 's' || keysym == 'S') {
        s.steer.keys.down = held;
    } else {
        return false;
    }
    return true;
}

/* Space, Up or Return: a hop, and a paused game goes on. */
static void on_the_jump_key(void) {
    s.steer.keys.jump = !s.climb.paused;
    leafleap_pause(&s.climb, false);
}

/* A key pressed that is not held to steer: a hop, P, N, Escape. */
static void on_command_key(uint32_t keysym) {
    if (keysym == ' ' || keysym == KEY_RETURN || keysym == KEY_UP || keysym == 'w' || keysym == 'W') {
        on_the_jump_key();
    } else if (keysym == 'p' || keysym == 'P') {
        leafleap_pause(&s.climb, !s.climb.paused);
    } else if (keysym == 'n' || keysym == 'N') {
        new_climb();
    } else if (keysym == KEY_ESCAPE) {
        ui_popup_close(&s.help);
        ui_menu_close(&s.menu);
        leafleap_pause(&s.climb, true);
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

static void on_event(const struct window_event *ev) {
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

/* How long to wait for an event: until the next step is due while the climb goes on, else a while. */
static int wait_ms(void) {
    int64_t left_us = LEAFLEAP_STEP_US - s.owed_us;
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

/* ── the start and the end ─────────────────────────────────────────────── */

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

/* The highest leaf of the climbs before, from the player's file; not kept when there is no home to keep it in. */
static void read_the_best(void) {
    const char *home = getenv("HOME");
    home = home != NULL ? home : "/root";
    if (scorefile_path(home, "leafleap", s.best_path, sizeof s.best_path)) {
        s.best = scorefile_read(s.best_path);
    }
}

static bool say_how_to_call(void) {
    fprintf(stderr, "usage: rio-leafleap [-figures] [-nocamera] [-auto] [-seed N]\n"
                    "  -figures   frames, drawing time, the camera's pictures and the kit's time, once a second on stderr\n"
                    "  -nocamera  the keys alone: the camera is never opened\n"
                    "  -auto      the game plays itself\n"
                    "  -seed N    the same beanstalks each time\n");
    return false;
}

/* The number after -seed; false when it is none. */
static bool read_the_seed(const char *text) {
    char *end = NULL;
    errno = 0;
    s.seed = text != NULL ? strtoull(text, &end, 10) : 0;
    s.seeded = text != NULL && end != text && *end == '\0' && errno == 0;
    return s.seeded;
}

/* The command line. False, with how to call the program said, for anything it does not know. */
static bool read_the_arguments(int argc, char **argv) {
    s.figures_wanted = getenv("LEAFLEAP_FIGURES") != NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-figures") == 0) {
            s.figures_wanted = true;
        } else if (strcmp(argv[i], "-nocamera") == 0) {
            s.no_camera = true;
        } else if (strcmp(argv[i], "-auto") == 0) {
            s.plays_itself = true;
        } else if (strcmp(argv[i], "-seed") != 0 || !read_the_seed(i + 1 < argc ? argv[++i] : NULL)) {
            return say_how_to_call();
        }
    }
    return true;
}

/* The font and the window; false, with why said, when either is not to be had. */
static bool open_the_window(void) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-leafleap: no font\n");
        return false;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Leafleap") != 0) {
        fprintf(stderr, "rio-leafleap: %s\n", strerror(errno));
        return false;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    return true;
}

int main(int argc, char **argv) {
    if (!read_the_arguments(argc, argv)) {
        return 2;
    }
    if (!open_the_window()) {
        return 1;
    }
    s.camera = s.no_camera ? NULL : motion_camera_start(motion_camera_board());
    motion_camera_look(s.camera, &s.view);
    read_the_best();
    new_climb();
    draw_everything();
    run();
    keep_the_best();
    motion_camera_stop(s.camera);
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
