/* rio-mixer — the Mixer (plan E5.5): the volumes of the outputs, the inputs
 * and each playing program, as vertical faders in a window of their own.
 *
 * It shows what the sound server has. **Outputs**: one fader, the master,
 * named after the output everything plays through (soundd plays to one
 * device and has one volume for it). **Inputs**: the microphones that are
 * plugged in, the chosen one marked; no fader, because an input has no level
 * that could be set. **Programs**: one fader for each program playing now.
 *
 * A level is a word in the sound server's streams area (soundd's streams.h,
 * through System Settings' mixer.h), which soundd reads every period: a
 * fader moved is heard at once, and one moved in System Settings is followed
 * here within half a second.
 *
 *   rio-mixer
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "canvas.h"
#include "effects.h"
#include "fader.h"
#include "look.h"
#include "mixer.h"
#include "soundapply.h"
#include "soundin.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"

#define WIN_W 860
#define PAD 12
#define GROUP_H 300
#define OUTPUTS_W 132
#define INPUTS_W 220
#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define WIN_H (TOP + PAD + GROUP_H + PAD)
#define TITLE_Y 22  /* in a group, from its top: the baseline of its title */
#define NAME_Y 46   /* of a fader's name, and of a group's first line */
#define LINE_H 20   /* from one line of a group to the next */
#define TRACK_TOP 60
#define TRACK_H 170
#define TRACK_W 6
#define KNOB_W 30
#define KNOB_H 14
#define PERCENT_Y (TRACK_TOP + TRACK_H + 26)
#define MUTE_TOP (TRACK_TOP + TRACK_H + 36)
#define MUTE_W 56
#define MUTE_H 24
#define DOT 6      /* the mark before the chosen input, in the group's margin */
#define SMALL 12.0f /* names and notes */
#define REFRESH_MS 500
#define WHEEL_UP 8u /* the pointer's buttons, as the display server sends a notch of the wheel */
#define WHEEL_DOWN 16u
#define MASTER_KEY 0u
#define NO_KEY UINT32_MAX
#define KEYS (1u + STREAMS_SLOTS)

/* One fader: whose volume it is (MASTER_KEY, or 1 + a program's slot in the
 * streams area), its level and the name over it. */
struct strip {
    uint32_t key;
    uint32_t level;
    char name[SOUNDOUT_NAME];
};

/* What the window shows, as it was last read: compared with the next
 * reading to see whether anything is to be drawn again. */
struct picture {
    bool serving; /* a sound server runs: there is a master and there may be programs */
    struct strip master;
    struct strip program[STREAMS_SLOTS];
    uint32_t programs;
    struct usbin input[USBIN_MAX];
    uint32_t inputs, chosen_input;
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct streams_area *area; /* mapped the first time it can be */
    struct picture now;
    struct fader_mute mute[KEYS]; /* by a strip's key */
    uint32_t dragging;            /* the key of the fader the pointer holds, or NO_KEY */
    uint32_t buttons;             /* the pointer's, at the last event */
    bool closing;                 /* File, Close was chosen */
} s = {.dragging = NO_KEY};

enum { ID_CLOSE = 1, ID_REFRESH };

static struct ui_menu_item file_items[] = {{"Close", ID_CLOSE, false}};
static struct ui_menu_item view_items[] = {{"Refresh", ID_REFRESH, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 1}, {"View", view_items, 1}};

/* ── what the sound server has ─────────────────────────────────────────── */

/* The streams area while a sound server runs on it, mapped the first time
 * it can be (the server may start after the mixer); NULL without one. */
static struct streams_area *serving_area(void) {
    if (s.area == NULL) {
        s.area = mixer_attach();
    }
    return s.area != NULL && mixer_serving(s.area) ? s.area : NULL;
}

/* The master, named after the output the sound server plays through. */
static void look_at_the_output(struct picture *p, const struct streams_area *a) {
    struct soundout outputs[SOUNDOUT_MAX];
    uint32_t chosen = 0, count = soundapply_list(outputs, SOUNDOUT_MAX, &chosen);
    p->master.key = MASTER_KEY;
    p->master.level = fader_clamp(mixer_master(a));
    snprintf(p->master.name, sizeof p->master.name, "%s", chosen < count ? outputs[chosen].name : "Master");
}

/* The programs playing now, each keyed by its slot. */
static void look_at_the_programs(struct picture *p, const struct streams_area *a) {
    struct mixer_stream playing[STREAMS_SLOTS];
    p->programs = mixer_streams(a, playing, STREAMS_SLOTS);
    for (uint32_t i = 0; i < p->programs; i++) {
        p->program[i].key = 1u + playing[i].slot;
        p->program[i].level = fader_clamp(playing[i].percent);
        snprintf(p->program[i].name, sizeof p->program[i].name, "%s", playing[i].name);
    }
}

/* Everything the window shows, read now. */
static void take_a_picture(struct picture *p) {
    const struct streams_area *a = serving_area();
    memset(p, 0, sizeof *p);
    p->serving = a != NULL;
    if (a != NULL) {
        look_at_the_output(p, a);
        look_at_the_programs(p, a);
    }
    p->inputs = soundin_list(p->input, USBIN_MAX, &p->chosen_input);
}

/* The mutes brought in line with the levels read: a fader somebody raised
 * is not muted, and a fader that is gone (its program ended, the server
 * stopped) forgets its mute and lets go of the pointer. */
static void follow_the_levels(const struct picture *p) {
    bool there[KEYS] = {false};
    there[MASTER_KEY] = p->serving;
    for (uint32_t i = 0; i < p->programs; i++) {
        there[p->program[i].key] = true;
        fader_mute_follow(&s.mute[p->program[i].key], p->program[i].level);
    }
    fader_mute_follow(&s.mute[MASTER_KEY], p->serving ? p->master.level : 0);
    for (uint32_t key = 0; key < KEYS; key++) {
        if (!there[key]) {
            s.mute[key] = (struct fader_mute){0};
            s.dragging = s.dragging == key ? NO_KEY : s.dragging;
        }
    }
}

/* The picture read again; true when it is not the one shown. */
static bool refresh(void) {
    struct picture p;
    bool changed;
    take_a_picture(&p);
    follow_the_levels(&p);
    changed = memcmp(&p, &s.now, sizeof p) != 0;
    s.now = p;
    return changed;
}

/* A fader's level stored where soundd reads it, and shown. Only a strip of
 * the picture is given, and the picture has strips only while the area is
 * mapped. */
static void set_level(struct strip *st, uint32_t level) {
    st->level = level;
    fader_mute_follow(&s.mute[st->key], level);
    if (st->key == MASTER_KEY) {
        mixer_set_master(s.area, level);
    } else {
        mixer_set_stream(s.area, st->key - 1u, level);
    }
}

/* ── where things stand ────────────────────────────────────────────────── */

static struct canvas_rect outputs_box(void) {
    return (struct canvas_rect){PAD, TOP + PAD, OUTPUTS_W, GROUP_H};
}

static struct canvas_rect inputs_box(void) {
    return (struct canvas_rect){2 * PAD + OUTPUTS_W, TOP + PAD, INPUTS_W, GROUP_H};
}

static struct canvas_rect programs_box(void) {
    int32_t x = 3 * PAD + OUTPUTS_W + INPUTS_W;
    return (struct canvas_rect){x, TOP + PAD, WIN_W - x - PAD, GROUP_H};
}

static struct fader_layout programs_layout(void) {
    return fader_lay_out(s.now.programs, programs_box().w);
}

/* How many faders the window shows: the master and the programs that fit. */
static uint32_t strips_shown(void) {
    return s.now.serving ? 1u + programs_layout().shown : 0;
}

/* Fader `number` of those shown (the master is 0), and the column it stands in. */
static struct strip *strip_number(uint32_t number, struct canvas_rect *column) {
    struct canvas_rect box = programs_box();
    int32_t pitch = programs_layout().pitch;
    if (number == 0) {
        *column = outputs_box();
        return &s.now.master;
    }
    *column = (struct canvas_rect){box.x + (int32_t)(number - 1u) * pitch, box.y, pitch, box.h};
    return &s.now.program[number - 1u];
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The fader whose column holds (x, y), with the column; NULL when none does. */
static struct strip *strip_at(int32_t x, int32_t y, struct canvas_rect *column) {
    for (uint32_t n = 0; n < strips_shown(); n++) {
        struct strip *st = strip_number(n, column);
        if (inside(*column, x, y)) {
            return st;
        }
    }
    return NULL;
}

/* The shown fader with this key, with its column; NULL when it is not shown. */
static struct strip *strip_keyed(uint32_t key, struct canvas_rect *column) {
    for (uint32_t n = 0; n < strips_shown(); n++) {
        struct strip *st = strip_number(n, column);
        if (st->key == key) {
            return st;
        }
    }
    return NULL;
}

static struct fader_track track_in(struct canvas_rect column) {
    return (struct fader_track){column.y + TRACK_TOP, TRACK_H};
}

/* Where a press takes hold of the fader: its track with the knob's reach around it. */
static struct canvas_rect grip_in(struct canvas_rect column) {
    return (struct canvas_rect){column.x, column.y + TRACK_TOP - KNOB_H, column.w, TRACK_H + 2 * KNOB_H};
}

static struct canvas_rect mute_in(struct canvas_rect column) {
    int32_t w = column.w - PAD < MUTE_W ? column.w - PAD : MUTE_W;
    return (struct canvas_rect){column.x + (column.w - w) / 2, column.y + MUTE_TOP, w, MUTE_H};
}

/* ── the window ────────────────────────────────────────────────────────── */

static canvas_color accent(void) {
    return canvas_rgba(46, 204, 180, 255);
}

/* `text` cut until it is no wider than `width` at the small size. */
static void fit_label(const char *text, int32_t width, char out[FADER_LABEL_ROOM]) {
    uint32_t chars = (uint32_t)strlen(text);
    fader_label(text, chars, out);
    while (chars > 1u && canvas_text_width(&s.font, SMALL, out) > width) {
        fader_label(text, --chars, out);
    }
}

/* Words in the middle of a column, their baseline `down` rows under its top. */
static void draw_centred(struct canvas_rect column, int32_t down, float px, const char *text, canvas_color color) {
    int32_t x = column.x + (column.w - canvas_text_width(&s.font, px, text)) / 2;
    (void)canvas_text(&s.win.canvas, &s.font, x, column.y + down, px, text, color);
}

/* A group's plate and its title. */
static void draw_group(struct canvas_rect box, const char *title) {
    canvas_round_rect(&s.win.canvas, box, 10, look_field(70));
    (void)canvas_text(&s.win.canvas, &s.font, box.x + PAD, box.y + TITLE_Y, 14.0f, title, look_ink());
}

/* Line `line` of a group (0 is the first under its title): small words, cut to the group's width. */
static void draw_line(struct canvas_rect box, uint32_t line, const char *text, canvas_color color) {
    char shown[FADER_LABEL_ROOM];
    fit_label(text, box.w - 2 * PAD, shown);
    (void)canvas_text(&s.win.canvas, &s.font, box.x + PAD, box.y + NAME_Y + (int32_t)line * LINE_H, SMALL, shown, color);
}

/* A fader's rail, the part of it under the knob lit (grey while muted), and the knob. */
static void draw_track(struct fader_track t, int32_t middle, uint32_t level, bool muted) {
    struct canvas *c = &s.win.canvas;
    int32_t knob = fader_knob_y(t, level);
    canvas_round_rect(c, (struct canvas_rect){middle - TRACK_W / 2, t.top, TRACK_W, t.height}, TRACK_W / 2, look_field(160));
    canvas_round_rect(c, (struct canvas_rect){middle - TRACK_W / 2, knob, TRACK_W, t.top + t.height - knob}, TRACK_W / 2,
                      muted ? look_grey() : accent());
    canvas_round_rect(c, (struct canvas_rect){middle - KNOB_W / 2, knob - KNOB_H / 2, KNOB_W, KNOB_H}, 5, look_ink());
}

static void draw_button(struct canvas_rect b, const char *label, bool lit) {
    canvas_round_rect(&s.win.canvas, b, 8, lit ? accent() : look_field(200));
    draw_centred(b, 17, SMALL, label, lit ? canvas_rgba(10, 30, 28, 255) : look_ink());
}

/* One fader in its column: its name, the track, the level in percent, the mute. */
static void draw_strip(const struct strip *st, struct canvas_rect column) {
    char name[FADER_LABEL_ROOM], percent[8];
    bool muted = s.mute[st->key].muted;
    fit_label(st->name, column.w - 8, name);
    snprintf(percent, sizeof percent, "%u%%", fader_clamp(st->level));
    draw_centred(column, NAME_Y, SMALL, name, look_grey());
    draw_track(track_in(column), column.x + column.w / 2, st->level, muted);
    draw_centred(column, PERCENT_Y, 13.0f, percent, look_ink());
    draw_button(mute_in(column), "Mute", muted);
}

/* The faders shown, from `first` (0 is the master) up to `end`. */
static void draw_strips(uint32_t first, uint32_t end) {
    for (uint32_t n = first; n < end; n++) {
        struct canvas_rect column;
        const struct strip *st = strip_number(n, &column);
        draw_strip(st, column);
    }
}

static void draw_the_outputs(void) {
    draw_group(outputs_box(), "Outputs");
    if (!s.now.serving) {
        draw_line(outputs_box(), 0, "No sound server", look_grey());
    }
    draw_strips(0, s.now.serving ? 1u : 0);
}

/* A dot in the margin before line `line` of a group. */
static void mark_the_line(struct canvas_rect box, uint32_t line) {
    struct canvas_rect dot = {box.x + 3, box.y + NAME_Y + (int32_t)line * LINE_H - DOT, DOT, DOT};
    canvas_round_rect(&s.win.canvas, dot, DOT / 2, accent());
}

/* The microphones, the chosen one in ink with a dot before it; under them, why there is no fader. */
static void draw_the_inputs(void) {
    struct canvas_rect box = inputs_box();
    uint32_t last = (uint32_t)((GROUP_H - NAME_Y - PAD) / LINE_H);
    draw_group(box, "Inputs");
    for (uint32_t i = 0; i < s.now.inputs; i++) {
        bool chosen = i == s.now.chosen_input;
        draw_line(box, i, s.now.input[i].name, chosen ? look_ink() : look_grey());
        if (chosen) {
            mark_the_line(box, i);
        }
    }
    if (s.now.inputs == 0) {
        draw_line(box, 0, "No microphone is plugged in", look_grey());
    }
    draw_line(box, last - 1u, "An input has no level to set.", look_grey());
    draw_line(box, last, "Chosen in System Settings.", look_grey());
}

/* The programs' title: how many of them are shown, when not all fit. */
static void programs_title(char *out, size_t room) {
    struct fader_layout l = programs_layout();
    if (l.hidden != 0) {
        snprintf(out, room, "Programs (%u of %u shown)", l.shown, l.shown + l.hidden);
    } else {
        snprintf(out, room, "Programs");
    }
}

static void draw_the_programs(void) {
    char title[48];
    programs_title(title, sizeof title);
    draw_group(programs_box(), title);
    if (!s.now.serving) {
        draw_line(programs_box(), 0, "No sound server is running.", look_grey());
    } else if (s.now.programs == 0) {
        draw_line(programs_box(), 0, "Nothing is playing", look_grey());
    }
    draw_strips(1u, strips_shown());
}

/* All of the window under its tab, the menu last (its open list lies over the groups). */
static void draw_everything(void) {
    struct canvas_rect content = {0, UI_CONTENT_TOP, WIN_W, WIN_H - UI_CONTENT_TOP};
    do { /* said as a list where the desktop takes one (plan E2.17) */
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, content, UI_PAPER);
        draw_the_outputs();
        draw_the_inputs();
        draw_the_programs();
        ui_menu_draw(&s.menu, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, content);
}

/* ── the pointer ───────────────────────────────────────────────────────── */

/* The held fader follows the pointer's row; true when its level changed. */
static bool drag_to(int32_t y) {
    struct canvas_rect column;
    struct strip *st = strip_keyed(s.dragging, &column);
    uint32_t level = st != NULL ? fader_level_at(track_in(column), y) : 0;
    if (st == NULL || level == st->level) {
        return false;
    }
    set_level(st, level);
    return true;
}

/* A press: on a mute it is toggled, on a track the fader is held and comes to the pointer. True when something changed. */
static bool press(int32_t x, int32_t y) {
    struct canvas_rect column;
    struct strip *st = strip_at(x, y, &column);
    if (st == NULL) {
        return false;
    }
    if (inside(mute_in(column), x, y)) {
        set_level(st, fader_mute_toggle(&s.mute[st->key], st->level));
        return true;
    }
    if (inside(grip_in(column), x, y)) {
        s.dragging = st->key;
        return drag_to(y);
    }
    return false;
}

/* A notch of the wheel over a fader moves it a step; true when its level changed. */
static bool turn_the_wheel(int32_t x, int32_t y, bool up) {
    struct canvas_rect column;
    struct strip *st = strip_at(x, y, &column);
    uint32_t level = st != NULL ? fader_wheel(st->level, up) : 0;
    if (st == NULL || level == st->level) {
        return false;
    }
    set_level(st, level);
    return true;
}

/* A pointer event the menu left: the wheel, a press, or the held fader moved. True when something changed. */
static bool move_the_faders(const struct window_event *ev, bool pressed) {
    if ((ev->buttons & 1u) == 0) {
        s.dragging = NO_KEY;
    }
    if ((ev->buttons & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        return turn_the_wheel(ev->x, ev->y, (ev->buttons & WHEEL_UP) != 0);
    }
    return pressed ? press(ev->x, ev->y) : drag_to(ev->y);
}

/* What the menus' items do. */
static void on_menu(uint32_t id) {
    if (id == ID_CLOSE) {
        s.closing = true;
    } else if (id == ID_REFRESH) {
        (void)refresh();
    }
}

/* The pointer is the menu bar's first; what it did not take is the faders'. */
static void on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (s.buttons & 1u) == 0;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        on_menu(m.chosen);
    }
    if (m.taken || m.changed) {
        s.dragging = NO_KEY;
        draw_everything();
    } else if (move_the_faders(ev, pressed)) {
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

static int64_t milliseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Events are taken until the window is closed; twice a second the picture
 * is read again, and drawn when it changed (a program began or ended, a
 * level was set elsewhere). */
static void run(void) {
    struct window_event ev;
    int64_t looked = milliseconds();
    while (!s.closing) {
        int64_t wait = REFRESH_MS - (milliseconds() - looked);
        int got = ui_next_event(&s.ui, &ev, wait > 0 ? (int)wait : 0);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (milliseconds() - looked >= REFRESH_MS) {
            looked = milliseconds();
            if (refresh()) {
                draw_everything();
            }
        }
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

int main(void) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-mixer: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Mixer") != 0) {
        fprintf(stderr, "rio-mixer: %s\n", strerror(errno));
        return 1;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, sizeof titles / sizeof titles[0]);
    (void)refresh();
    draw_everything();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
