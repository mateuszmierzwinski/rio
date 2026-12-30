#include "controls.h"

#include <stdio.h>

#include "effects.h"
#include "look.h"
#include "slider.h"

#define EDGE 16         /* the lines' distance from the bar's sides */
#define SEEK_Y 12       /* the seek line's middle */
#define SEEK_REACH 12   /* how far above and below it a press still means it */
#define PLAY_X 16       /* the first button's box: play, then stop, then loop */
#define PLAY_Y 28
#define PLAY_SIDE 30
#define BUTTON_PITCH 38 /* from one button to the next */
#define BUTTONS 3
#define VOLUME_W 96     /* the volume line's length */
#define VOLUME_Y (PLAY_Y + PLAY_SIDE / 2)

#define ACCENT SLIDER_ACCENT
#define WHITE canvas_rgba(255, 255, 255, 255)
#define GROUND_OVER_PICTURE canvas_rgba(0, 0, 0, 150)

/* The buttons from the left, by what a press on each means. */
static const enum controls_part buttons[BUTTONS] = {CONTROLS_PLAY, CONTROLS_STOP, CONTROLS_LOOP};

struct canvas_rect controls_fit(int32_t film_w, int32_t film_h, int32_t most_w, int32_t most_h) {
    int64_t w = most_w, h = most_h;
    if (film_w > 0 && film_h > 0 && (int64_t)film_w * most_h <= (int64_t)film_h * most_w) {
        w = (int64_t)film_w * most_h / film_h; /* the height binds */
    } else if (film_w > 0 && film_h > 0) {
        h = (int64_t)film_h * most_w / film_w; /* the width binds */
    }
    w &= ~1ll, h &= ~1ll;
    return (struct canvas_rect){0, 0, (int32_t)(w < 2 ? 2 : w), (int32_t)(h < 2 ? 2 : h)};
}

static int32_t volume_left(const struct controls *c) {
    return c->width - EDGE - VOLUME_W;
}

enum controls_part controls_at(const struct controls *c, int32_t x, int32_t y) {
    if (y < 0 || y >= CONTROLS_BAR || x < 0 || x >= c->width) {
        return CONTROLS_NOTHING;
    }
    if (y < SEEK_Y + SEEK_REACH) {
        return x >= EDGE - 6 && x < c->width - EDGE + 6 ? CONTROLS_SEEK : CONTROLS_NOTHING;
    }
    if (x >= PLAY_X - 4 && x < PLAY_X - 4 + BUTTONS * BUTTON_PITCH) {
        return buttons[(x - (PLAY_X - 4)) / BUTTON_PITCH];
    }
    return x >= volume_left(c) - 8 ? CONTROLS_VOLUME : CONTROLS_NOTHING;
}

/* How far along a line from `left`, `length` long, x is: 0 to 1000. */
static int64_t along(int32_t x, int32_t left, int32_t length) {
    int64_t at = length > 0 ? (int64_t)(x - left) * 1000 / length : 0;
    return at < 0 ? 0 : at > 1000 ? 1000 : at;
}

int64_t controls_seek_ms(const struct controls *c, int32_t x) {
    return c->length_ms > 0 ? c->length_ms * along(x, EDGE, c->width - 2 * EDGE) / 1000 : 0;
}

int32_t controls_volume_at(const struct controls *c, int32_t x) {
    return (int32_t)(along(x, volume_left(c), VOLUME_W) / 10);
}

#define ONE_TIME 10u /* "99:59:59" and its end */

/* "m:ss", or "h:mm:ss" from an hour on; times past 99 hours show their last two digits of hours. */
static void one_time(char out[ONE_TIME], int64_t ms) {
    int64_t s = ms > 0 ? ms / 1000 : 0;
    unsigned hours = (unsigned)(s / 3600 % 100), minutes = (unsigned)(s / 60 % 60), seconds = (unsigned)(s % 60);
    if (s >= 3600) {
        snprintf(out, ONE_TIME, "%u:%02u:%02u", hours, minutes, seconds);
    } else {
        snprintf(out, ONE_TIME, "%u:%02u", minutes, seconds);
    }
}

void controls_clock(char out[CONTROLS_CLOCK], int64_t time_ms, int64_t length_ms) {
    char at[ONE_TIME], of[ONE_TIME];
    one_time(at, time_ms);
    one_time(of, length_ms);
    snprintf(out, CONTROLS_CLOCK, length_ms > 0 ? "%s / %s" : "%s", at, of);
}

/* A line from x, `length` long, filled up to `filled` thousandths, with a knob where the filling ends. */
static void draw_line(struct canvas *to, int32_t x, int32_t y, int32_t length, int64_t filled, bool lit) {
    const struct slider line = {.x = x, .y = y, .length = length, .least = 0.0f, .most = 1000.0f};
    slider_draw(to, &line, (float)filled, lit);
}

/* Button `index`'s left edge. */
static int32_t button_x(int32_t index) {
    return PLAY_X + index * BUTTON_PITCH;
}

/* A button's round plate with a sheen, brighter under the pointer. */
static void draw_plate(struct canvas *to, int32_t x, int32_t y, canvas_color color, bool lit) {
    canvas_round_rect(to, (struct canvas_rect){x, y, PLAY_SIDE, PLAY_SIDE}, PLAY_SIDE / 2, color);
    canvas_round_rect(to, (struct canvas_rect){x + 3, y + 2, PLAY_SIDE - 6, PLAY_SIDE / 2 - 2}, PLAY_SIDE / 4,
                      canvas_rgba(255, 255, 255, lit ? 90 : 44));
}

/* The play button: on its blue plate two bars while it plays and a triangle while it does not. */
static void draw_play(struct canvas *to, int32_t top, const struct controls *c) {
    int32_t x = button_x(0), y = top + PLAY_Y;
    const float triangle[6] = {(float)x + 11.0f, (float)y + 8.0f, (float)x + 11.0f, (float)y + 22.0f, (float)x + 22.5f, (float)y + 15.0f};
    draw_plate(to, x, y, ACCENT, c->lit == CONTROLS_PLAY);
    if (c->playing) {
        canvas_fill(to, (struct canvas_rect){x + 10, y + 9, 4, 12}, WHITE);
        canvas_fill(to, (struct canvas_rect){x + 17, y + 9, 4, 12}, WHITE);
    } else {
        canvas_triangle(to, triangle, WHITE);
    }
}

/* The stop button: a square on a blue plate. */
static void draw_stop(struct canvas *to, int32_t top, const struct controls *c) {
    int32_t x = button_x(1), y = top + PLAY_Y;
    draw_plate(to, x, y, ACCENT, c->lit == CONTROLS_STOP);
    canvas_fill(to, (struct canvas_rect){x + 10, y + 10, 10, 10}, WHITE);
}

/* The loop button: a track that closes on itself with an arrow's head on it; its plate is blue while the film
 * loops and grey while it does not. */
static void draw_loop(struct canvas *to, int32_t top, const struct controls *c) {
    int32_t x = button_x(2), y = top + PLAY_Y;
    canvas_color plate = c->looping ? ACCENT : canvas_rgba(128, 128, 128, 170);
    const float head[6] = {(float)x + 14.0f, (float)y + 5.5f, (float)x + 14.0f, (float)y + 14.5f, (float)x + 19.5f, (float)y + 10.0f};
    draw_plate(to, x, y, plate, c->lit == CONTROLS_LOOP);
    canvas_round_rect(to, (struct canvas_rect){x + 7, y + 9, 16, 12}, 5, WHITE);
    canvas_round_rect(to, (struct canvas_rect){x + 9, y + 11, 12, 8}, 3, plate);
    canvas_triangle(to, head, WHITE);
}

/* The clock beside the buttons and the volume line's name. */
static void draw_words(struct canvas *to, int32_t top, const struct canvas_font *font, const struct controls *c) {
    char clock[CONTROLS_CLOCK];
    controls_clock(clock, c->time_ms, c->length_ms);
    (void)canvas_text(to, font, button_x(BUTTONS) + 6, top + PLAY_Y + 20, 14.0f, clock, c->over_picture ? WHITE : look_ink());
    (void)canvas_text(to, font, volume_left(c) - 62, top + PLAY_Y + 20, 13.0f, "Volume", c->over_picture ? WHITE : look_grey());
}

void controls_draw(struct canvas *to, int32_t top, const struct canvas_font *font, const struct controls *c) {
    int64_t played = c->length_ms > 0 ? c->time_ms * 1000 / c->length_ms : 0;
    /* over a window's glass the bar has no ground of its own: the glass shows under it */
    canvas_fill(to, (struct canvas_rect){0, top, c->width, CONTROLS_BAR}, c->over_picture ? GROUND_OVER_PICTURE : 0);
    draw_line(to, EDGE, top + SEEK_Y, c->width - 2 * EDGE, played < 0 ? 0 : played > 1000 ? 1000 : played,
              c->lit == CONTROLS_SEEK);
    draw_play(to, top, c);
    draw_stop(to, top, c);
    draw_loop(to, top, c);
    draw_line(to, volume_left(c), top + VOLUME_Y, VOLUME_W, (int64_t)c->volume * 10, c->lit == CONTROLS_VOLUME);
    if (font != NULL) {
        draw_words(to, top, font, c);
    }
}
