#include "look.h"
#include "desktop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "launch.h"
#include "rects.h"

#define INK look_ink()
#define GREY look_grey()
#define ROW_H 35       /* a task's plate and the gap under it */
#define TASKS_TOP 150
#define FOOT_ROOM 40   /* under the last row: the status icons */
#define TASK_ICON 21   /* two thirds of the 32 it was (Matt, 2026-12-23) */
#define PAD 12
#define PANEL_NARROWEST 154 /* two thirds of the 230 it was */
#define CLOCK_PX 44.0f
#define METERS_Y 90
#define METER_GAP 8    /* clear between two meters */
#define MENU_TAB_ROUND 16
#define ICON_NAME_ROOM 96 /* a name under a desktop icon: its column less a margin */
#define CLOSE_MARK_ROOM 22 /* a task plate's right end: its close mark */

/* ── the desktop's icons ──────────────────────────────────────────────────── */

static void say(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *text,
                canvas_color color) {
    if (f != NULL) {
        canvas_text(c, f, x, y, px, text, color);
    }
}

static int32_t say_width(const struct canvas_font *f, float px, const char *text) {
    return f != NULL ? canvas_text_width(f, px, text) : 0;
}

/* Words cut to `room` pixels, ".." in place of what did not fit (never
 * inside a UTF-8 character). */
static void say_fitted(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *text,
                       int32_t room, canvas_color color) {
    char cut[64];
    size_t n = strlen(text) < sizeof cut - 3u ? strlen(text) : sizeof cut - 3u;
    memcpy(cut, text, n), cut[n] = '\0';
    while (n > 1 && say_width(f, px, cut) > room) {
        n--;
        while (n > 1 && ((uint8_t)cut[n] & 0xc0u) == 0x80u) {
            n--;
        }
        memcpy(cut + n, "..", 3);
    }
    say(c, f, x, y, px, cut, color);
}

/* A name under an icon: cut to its column, centred, on a soft light plate so
 * it reads on any wallpaper; on the selection's blue when the icon is picked out. */
static void icon_name(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, const char *text, bool selected) {
    char cut[40];
    size_t n = strlen(text) < sizeof cut - 3u ? strlen(text) : sizeof cut - 3u;
    int32_t w;
    memcpy(cut, text, n), cut[n] = '\0';
    while (n > 1 && say_width(f, 15.0f, cut) > ICON_NAME_ROOM) {
        n--;
        while (n > 1 && ((uint8_t)cut[n] & 0xc0u) == 0x80u) {
            n--;
        }
        memcpy(cut + n, "..", 3);
    }
    w = say_width(f, 15.0f, cut);
    canvas_round_rect(c, (struct canvas_rect){x - w / 2 - 6, y - 15, w + 12, 21}, 8,
                      selected ? canvas_rgba(47, 111, 192, 235) : look_glass(110));
    say(c, f, x - w / 2, y, 15.0f, cut, selected ? canvas_rgba(255, 255, 255, 255) : INK);
}

static int32_t selected_icon = -1;

/* Every icon of the desktop where it stands, its name under it; the one
 * picked out on a plate. */
static void draw_icons(struct canvas *wallpaper, const struct canvas_font *font) {
    uint32_t n = 0;
    const struct launch_entry *e = launch_desktop(&n);
    int32_t size = wallpaper->height * 64 / 1080;
    for (uint32_t i = 0; i < n; i++) {
        struct canvas_rect b = launch_icon_box(wallpaper->height, i);
        int32_t mid = b.x + b.w / 2;
        if ((int32_t)i == selected_icon) {
            canvas_round_rect(wallpaper, (struct canvas_rect){b.x + 4, b.y - 6, b.w - 8, size + 12}, 10, canvas_rgba(47, 111, 192, 70));
        }
        icon_draw(wallpaper, e[i].icon, mid - size / 2, b.y, size);
        icon_name(wallpaper, font, mid, b.y + size + 22, e[i].label, (int32_t)i == selected_icon);
    }
}

/* The wallpaper as it was before any icon or the Menu's tab was drawn on
 * it: what the icons are drawn over again when they change or move. */
static struct canvas bare;

/* Keeps the wallpaper's pixels. Without memory nothing is kept, and an icon
 * that goes or moves stays drawn until the wallpaper is made anew. */
static void keep_the_bare_wallpaper(const struct canvas *wallpaper) {
    if (bare.width != wallpaper->width || bare.height != wallpaper->height) {
        free(bare.px);
        bare = (struct canvas){.px = malloc((size_t)wallpaper->width * (size_t)wallpaper->height * 4u),
                               .width = wallpaper->width, .height = wallpaper->height, .stride = wallpaper->width};
    }
    if (bare.px != NULL) {
        canvas_copy(&bare, 0, 0, wallpaper, (struct canvas_rect){0, 0, wallpaper->width, wallpaper->height});
    }
}

void desktop_icons(struct canvas *wallpaper, const struct canvas_font *font) {
    keep_the_bare_wallpaper(wallpaper);
    draw_icons(wallpaper, font);
}

void desktop_icons_changed(struct canvas *wallpaper, const struct canvas_font *font) {
    if (bare.px != NULL && bare.width == wallpaper->width && bare.height == wallpaper->height) {
        canvas_copy(wallpaper, 0, 0, &bare, (struct canvas_rect){0, 0, bare.width, bare.height});
    }
    draw_icons(wallpaper, font);
    desktop_menu_tab(wallpaper, font);
}

void desktop_icon_selected(int32_t icon) {
    selected_icon = icon;
}

/* The Menu's tab: a bubble out of the screen's top left corner, on the
 * wallpaper like the icons; the menu unfolds under it, to the right. */
void desktop_menu_tab(struct canvas *wallpaper, const struct canvas_font *font) {
    struct canvas_rect b = desktop_menu_tab_at();
    canvas_round_rect(wallpaper, (struct canvas_rect){-MENU_TAB_ROUND, -MENU_TAB_ROUND, b.w + MENU_TAB_ROUND, b.h + MENU_TAB_ROUND},
                      MENU_TAB_ROUND, look_glass(215));
    for (int32_t i = 0; i < 3; i++) {
        canvas_fill(wallpaper, (struct canvas_rect){14, 10 + i * 5, 14, 2}, INK);
    }
    say(wallpaper, font, 36, 21, 15.0f, "Menu", INK);
}

struct canvas_rect desktop_menu_tab_at(void) {
    return (struct canvas_rect){0, 0, 88, 32};
}

bool desktop_on_menu_button(int32_t x, int32_t y) {
    struct canvas_rect b = desktop_menu_tab_at();
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

/* ── the panel ────────────────────────────────────────────────────────────── */

uint32_t panel_windows_text(const struct panel_state *st, uint32_t (*pid_of)(uint32_t window), char *out, uint32_t room) {
    uint32_t at = 0;
    out[0] = '\0';
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        const struct panel_task *t = &st->task[i];
        int n = snprintf(out + at, room - at, "%u %u %s\n", t->window, pid_of != NULL ? pid_of(t->window) : 0u,
                         t->name != NULL ? t->name : "");
        if (n < 0 || (uint32_t)n >= room - at) {
            out[at] = '\0'; /* a line that does not fit is left out whole */
            break;
        }
        at += (uint32_t)n;
    }
    return at;
}

void panel_add_task(struct panel_state *st, uint32_t window, enum icon icon, const char *name, const char *note,
                    uint8_t mark, uint32_t top) {
    if (st->tasks >= PANEL_TASKS_MAX) {
        return;
    }
    st->task[st->tasks] = (struct panel_task){.window = window, .icon = icon, .name = name, .note = note, .mark = mark};
    st->active = window == top && window != 0 ? st->tasks : st->active;
    st->tasks++;
}

struct canvas_rect desktop_panel_at(int32_t width, int32_t height) {
    int32_t w = width * 200 / 1920;
    w = w < PANEL_NARROWEST ? PANEL_NARROWEST : w;
    return (struct canvas_rect){width - w, 0, w, height};
}

int32_t desktop_panel_height(uint32_t tasks, int32_t most) {
    int32_t rows = (int32_t)(tasks < PANEL_TASKS_MAX ? tasks : PANEL_TASKS_MAX);
    int32_t h = TASKS_TOP + rows * ROW_H + FOOT_ROOM;
    return h < most ? h : most;
}

static struct canvas_rect row_box(int32_t width, uint32_t i) {
    return (struct canvas_rect){6, TASKS_TOP + (int32_t)i * ROW_H, width - 12, ROW_H - 3};
}

uint32_t desktop_panel_window_at(struct canvas_rect at, const struct panel_state *st, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        struct canvas_rect b = row_box(at.w, i);
        if (x >= at.x + b.x && x < at.x + b.x + b.w && y >= at.y + b.y && y < at.y + b.y + b.h) {
            return st->task[i].window;
        }
    }
    return 0;
}

uint32_t desktop_panel_close_at(struct canvas_rect at, const struct panel_state *st, int32_t x, int32_t y) {
    return x >= at.x + at.w - 6 - CLOSE_MARK_ROOM ? desktop_panel_window_at(at, st, x, y) : 0;
}

/* Light glass: the blurred wallpaper under the panel, frosted nearly white,
 * a hairline round it, rounded. */
void desktop_panel_glass(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at) {
    struct canvas_rect all = {0, 0, panel->width, panel->height};
    canvas_fill(panel, all, 0);
    canvas_draw(panel, 0, 0, blurred, at, 255);
    canvas_frost(panel, all, 170, 40);
    if (look_themed()) {
        canvas_fill_over(panel, all, look_glass(look_dark() ? 205 : 110)); /* the shade over the frost; plain day stays as it was */
    }
    canvas_fill_over(panel, (struct canvas_rect){0, 0, 1, panel->height}, canvas_rgba(120, 135, 150, 60));
    canvas_fill_over(panel, (struct canvas_rect){0, panel->height - 1, panel->width, 1}, canvas_rgba(120, 135, 150, 60));
    canvas_round_bottom_left(panel, 18); /* a tab out of the screen's corner: its other corners are the screen's */
}

/* The time and, under it, the date in smaller letters: both centred. */
static void clock_and_date(struct canvas *c, const struct panel_state *st) {
    char time[8];
    const char *half = "";
    int hour = (int)(st->hour % 24), minute = (int)(st->minute % 60);
    if (st->clock12) {
        snprintf(time, sizeof time, "%d:%02d", hour % 12 == 0 ? 12 : hour % 12, minute);
        half = hour < 12 ? "AM" : "PM";
    } else {
        snprintf(time, sizeof time, "%02d:%02d", hour, minute);
    }
    int32_t w = say_width(st->font, CLOCK_PX, time), tail = half[0] != '\0' ? say_width(st->font, 15.0f, half) + 5 : 0;
    int32_t x = (c->width - w - tail) / 2;
    say(c, st->font, x, 50, CLOCK_PX, time, INK);
    say(c, st->font, x + w + 5, 50, 15.0f, half, GREY);
    say(c, st->font, (c->width - say_width(st->font, 14.0f, st->date)) / 2, 72, 14.0f, st->date, GREY);
}

#define STATUS_INK (look_dark() ? 0xffd5dde8u : 0xff3a4552u)
#define STATUS_DIM (look_dark() ? 0xff66728au : 0xffa9b3bdu) /* an icon whose thing is not there */
#define STATUS_FOOT 22         /* the icons' top, from the panel's foot */
#define STATUS_SOUND_X 22      /* the sound icon, from the network icon */
#define STATUS_BT_X 46         /* the Bluetooth icon, from the network icon */
#define STATUS_WIFI_X 66       /* the Wi-Fi icon, from the network icon */
#define FOOT_SHEET_GAP 8       /* between a sheet and the screen's edges */
#define TIP_PX 13.0f
#define TIP_PAD 9

/* Bluetooth's mark, small: an upright and the two points to its right. */
static void bluetooth_icon(struct canvas *c, int32_t x, int32_t y, canvas_color ink) {
    const float upper[6] = {(float)x + 3, (float)y - 1, (float)x + 8, (float)y + 2.5f, (float)x + 3, (float)y + 6};
    const float lower[6] = {(float)x + 3, (float)y + 5, (float)x + 8, (float)y + 8.5f, (float)x + 3, (float)y + 12};
    canvas_fill(c, (struct canvas_rect){x + 2, y - 1, 2, 13}, ink);
    canvas_triangle(c, upper, ink);
    canvas_triangle(c, lower, ink);
}

/* Wired network (a plug's two prongs on a body) and sound (a speaker and a
 * wave), small, at the panel's foot: what the board has, each dimmed when it
 * is not there (no address; no sound server). */
static void status_icons(struct canvas *c, const struct panel_state *st, int32_t y) {
    const canvas_color net = st->net_up ? STATUS_INK : STATUS_DIM, sound = st->sound_on ? STATUS_INK : STATUS_DIM;
    const float cone[6] = {(float)PAD + 25, (float)y + 5, (float)PAD + 30, (float)y, (float)PAD + 30, (float)y + 10};
    canvas_round_rect(c, (struct canvas_rect){PAD, y + 2, 9, 6}, 2, net);
    canvas_fill(c, (struct canvas_rect){PAD + 2, y, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + 6, y, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + 4, y + 8, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + STATUS_SOUND_X, y + 3, 4, 4}, sound);
    canvas_triangle(c, cone, sound);
    canvas_fill(c, (struct canvas_rect){PAD + 32, y + 3, 1, 4}, sound);
    canvas_fill(c, (struct canvas_rect){PAD + 34, y + 1, 1, 8}, sound);
    if (st->bt_there) {
        bluetooth_icon(c, PAD + STATUS_BT_X, y, st->bt_on ? STATUS_INK : STATUS_DIM);
    }
    if (st->wifi_there) {
        wifisheet_mark(c, PAD + STATUS_WIFI_X + 7, y - 1, st->wifi_on ? wifisheet_bars(st->wifi.signal) : 0, STATUS_INK, STATUS_DIM);
    }
}

struct canvas_rect desktop_foot_sheet_place(struct canvas_rect panel_at, struct canvas_rect screen, int32_t w, int32_t h) {
    struct canvas_rect at = {panel_at.x + panel_at.w - w, panel_at.y + panel_at.h + FOOT_SHEET_GAP, w, h};
    (void)rect_moved_inside(at, rect_grow(screen, -FOOT_SHEET_GAP), &at); /* a screen smaller than the sheet leaves it where it was */
    return at;
}

enum panel_status desktop_panel_status_at(struct canvas_rect at, int32_t x, int32_t y) {
    int32_t px = x - at.x - PAD, py = y - (at.y + at.h - STATUS_FOOT);
    if (py < -6 || py >= 17 || px < -5 || px >= STATUS_WIFI_X + 19) {
        return PANEL_STATUS_NONE;
    }
    if (px >= STATUS_WIFI_X - 5) {
        return PANEL_STATUS_WIFI; /* the caller knows whether the icon is there */
    }
    if (px >= STATUS_BT_X + 14) {
        return PANEL_STATUS_NONE;
    }
    if (px >= STATUS_BT_X - 5) {
        return PANEL_STATUS_BLUETOOTH; /* the caller knows whether the icon is there */
    }
    return px < STATUS_SOUND_X - 4 ? PANEL_STATUS_NETWORK : PANEL_STATUS_SOUND;
}

int32_t desktop_tip_text_width(const struct canvas_font *font, const char *text) {
    return say_width(font, TIP_PX, text);
}

struct canvas_rect desktop_tip_place(struct canvas_rect at, enum panel_status which, int32_t text_width,
                                     int32_t screen_width) {
    int32_t w = text_width + 2 * TIP_PAD, h = 28, x = at.x - w - 8;
    (void)which; /* both icons' tips stand in one place: beside the panel's foot */
    x = x + w > screen_width - 6 ? screen_width - 6 - w : x;
    return (struct canvas_rect){x < 6 ? 6 : x, at.y + at.h - STATUS_FOOT - 9, w, h};
}

void desktop_tip_draw(struct canvas *surface, const struct canvas_font *font, const char *text) {
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(225));
    say(surface, font, TIP_PAD, 19, TIP_PX, text, INK);
}

/* One meter: its bars and its name under them, `room` wide with a clear gap
 * kept to the next one, so four read as four. */
static void meter(struct canvas *c, const struct canvas_font *f, const struct panel_meter *m, int32_t x, int32_t room) {
    int32_t pitch = (room - METER_GAP) / (int32_t)PANEL_METER_BARS;
    for (uint32_t i = 0; i < PANEL_METER_BARS; i++) {
        int32_t h = 2 + m->bar[i] * 26 / 100;
        canvas_fill(c, (struct canvas_rect){x + (int32_t)i * pitch, METERS_Y + 28 - h, pitch - 1, h},
                    i + 1u == PANEL_METER_BARS ? 0xff2f7fd0u : 0xff7fa9cfu);
    }
    say(c, f, x, METERS_Y + 42, 11.0f, m->label, GREY);
}

static void mark(struct canvas *c, uint8_t which, int32_t x, int32_t mid) {
    if (which == PANEL_MARK_DOT) { /* a running window: its close mark, a small x */
        for (int32_t i = 0; i < 7; i++) {
            canvas_fill(c, (struct canvas_rect){x - 3 + i, mid - 3 + i, 2, 1}, STATUS_INK);
            canvas_fill(c, (struct canvas_rect){x - 3 + i, mid + 3 - i, 2, 1}, STATUS_INK);
        }
    } else if (which == PANEL_MARK_PAUSE) {
        canvas_fill(c, (struct canvas_rect){x - 2, mid - 6, 3, 12}, STATUS_INK);
        canvas_fill(c, (struct canvas_rect){x + 4, mid - 6, 3, 12}, STATUS_INK);
    }
}

static void task_row(struct canvas *c, const struct panel_state *st, uint32_t i) {
    const struct panel_task *t = &st->task[i];
    struct canvas_rect b = row_box(c->width, i);
    if (i == st->active) {
        canvas_round_rect(c, b, 8, look_field(170));
    }
    icon_draw(c, t->icon, b.x + 5, b.y + (b.h - TASK_ICON) / 2, TASK_ICON);
    int32_t room = b.w - TASK_ICON - 11 - CLOSE_MARK_ROOM;
    say_fitted(c, st->font, b.x + TASK_ICON + 11, b.y + (t->note != NULL ? 14 : 20), 13.0f, t->name, room, INK);
    if (t->note != NULL) {
        say_fitted(c, st->font, b.x + TASK_ICON + 11, b.y + 26, 10.0f, t->note, room, GREY);
    }
    mark(c, t->mark, b.x + b.w - 12, b.y + b.h / 2);
}

/* The four meters, each in its share of the panel's width. */
static void meters(struct canvas *panel, const struct panel_state *st) {
    int32_t step = (panel->width - 2 * PAD + METER_GAP) / (int32_t)PANEL_METERS;
    for (uint32_t i = 0; i < PANEL_METERS; i++) {
        meter(panel, st->font, &st->meter[i], PAD + (int32_t)i * step, step);
    }
}

#define METERS_STRIP_TOP (METERS_Y - 4)
#define METERS_STRIP_HEIGHT 54 /* the bars, their names, and a little round them */

struct canvas_rect desktop_panel_meters(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at,
                                        const struct panel_state *st) {
    struct canvas_rect strip = {0, METERS_STRIP_TOP, panel->width, METERS_STRIP_HEIGHT};
    canvas_fill(panel, strip, 0);
    canvas_draw(panel, 0, strip.y, blurred, (struct canvas_rect){at.x, at.y + strip.y, strip.w, strip.h}, 255);
    canvas_frost(panel, strip, 170, 40);
    if (look_themed()) {
        canvas_fill_over(panel, strip, look_glass(look_dark() ? 205 : 110));
    }
    canvas_fill_over(panel, (struct canvas_rect){0, strip.y, 1, strip.h}, canvas_rgba(120, 135, 150, 60));
    meters(panel, st);
    return strip;
}

int32_t desktop_panel_meter_at(struct canvas_rect at, int32_t x, int32_t y) {
    int32_t step = (at.w - 2 * PAD + METER_GAP) / (int32_t)PANEL_METERS;
    int32_t px = x - at.x - PAD, py = y - at.y - METERS_STRIP_TOP;
    if (step <= 0 || px < 0 || py < 0 || py >= METERS_STRIP_HEIGHT || px / step >= (int32_t)PANEL_METERS) {
        return -1;
    }
    return px / step;
}

struct canvas_rect desktop_panel_meters_at(const struct canvas *panel) {
    return (struct canvas_rect){0, METERS_STRIP_TOP, panel->width, METERS_STRIP_HEIGHT};
}

void desktop_panel_content(struct canvas *panel, const struct panel_state *st) {
    clock_and_date(panel, st);
    meters(panel, st);
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        task_row(panel, st, i);
    }
    status_icons(panel, st, panel->height - STATUS_FOOT);
}

void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at,
                   const struct panel_state *st) {
    desktop_panel_glass(panel, blurred, at);
    desktop_panel_content(panel, st);
}
