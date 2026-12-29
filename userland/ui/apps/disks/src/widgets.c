#include "widgets.h"

#include <math.h>

#include "effects.h"
#include "look.h"

#define PIE_STEPS 96 /* triangles round a whole pie */
#define TWO_PI 6.283185307179586

canvas_color widgets_accent(void) {
    return look_dark() ? 0xff5aa2f0u : 0xff2f7de1u;
}

canvas_color widgets_card(void) {
    return look_dark() ? 0xff222a3cu : 0xfffbfcfeu;
}

canvas_color widgets_side(void) {
    return look_dark() ? canvas_rgba(30, 36, 52, 215) : canvas_rgba(236, 239, 246, 215);
}

canvas_color widgets_track(void) {
    return look_dark() ? 0xff2e3850u : 0xffe9ecf3u;
}

canvas_color widgets_free(void) {
    return look_dark() ? 0xff48546cu : 0xffd9dde8u;
}

canvas_color widgets_colour(uint32_t i) {
    static const canvas_color colours[] = {0xff2f7de1u, 0xff34b17au, 0xffe59a2fu, 0xffb061d6u};
    return colours[i % (sizeof colours / sizeof colours[0])];
}

bool widgets_inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void widgets_text(const struct widgets *w, int32_t x, int32_t y, float px, const char *text, canvas_color ink) {
    canvas_text(w->canvas, w->font, x, y, px, text, ink);
}

void widgets_text_right(const struct widgets *w, int32_t right, int32_t y, float px, const char *text, canvas_color ink) {
    widgets_text(w, right - canvas_text_width(w->font, px, text), y, px, text, ink);
}

void widgets_text_centred(const struct widgets *w, struct canvas_rect r, float px, const char *text, canvas_color ink) {
    int32_t width = canvas_text_width(w->font, px, text);
    widgets_text(w, r.x + (r.w - width) / 2, r.y + (r.h + (int32_t)(px * 0.7f)) / 2, px, text, ink);
}

void widgets_button(const struct widgets *w, struct canvas_rect r, const char *label, bool strong, bool live) {
    canvas_color ground = strong && live ? widgets_accent() : widgets_track();
    canvas_color ink = strong && live ? 0xffffffffu : (live ? look_ink() : look_grey());
    canvas_round_rect(w->canvas, r, 7, ground);
    widgets_text_centred(w, r, 14.0f, label, ink);
}

void widgets_pair(const struct widgets *w, struct canvas_rect r, const char *first, const char *second_label,
                  bool second, bool live) {
    struct canvas_rect half = {r.x + (second ? r.w / 2 : 0) + 2, r.y + 2, r.w / 2 - 4, r.h - 4};
    struct canvas_rect left = {r.x, r.y, r.w / 2, r.h}, right = {r.x + r.w / 2, r.y, r.w / 2, r.h};
    canvas_round_rect(w->canvas, r, 7, widgets_track());
    canvas_round_rect(w->canvas, half, 6, live ? widgets_accent() : look_grey());
    widgets_text_centred(w, left, 14.0f, first, second ? (live ? look_ink() : look_grey()) : 0xffffffffu);
    widgets_text_centred(w, right, 14.0f, second_label, second ? 0xffffffffu : (live ? look_ink() : look_grey()));
}

bool widgets_pair_second(struct canvas_rect r, int32_t x) {
    return x >= r.x + r.w / 2;
}

void widgets_field(const struct widgets *w, struct canvas_rect r, const char *text, bool focused) {
    struct canvas_rect inner = {r.x + 1, r.y + 1, r.w - 2, r.h - 2};
    int32_t end;
    canvas_round_rect(w->canvas, r, 6, focused ? widgets_accent() : look_grey());
    canvas_round_rect(w->canvas, inner, 5, widgets_card());
    end = canvas_text(w->canvas, w->font, r.x + 9, r.y + r.h / 2 + 5, 14.0f, text, look_ink());
    if (focused) {
        canvas_fill(w->canvas, (struct canvas_rect){end + 1, r.y + 6, 1, r.h - 12}, look_ink());
    }
}

static uint64_t whole_of(const struct widgets_part *parts, uint32_t n) {
    uint64_t whole = 0;
    for (uint32_t i = 0; i < n; i++) {
        whole += parts[i].weight;
    }
    return whole;
}

void widgets_bar(const struct widgets *w, struct canvas_rect r, const struct widgets_part *parts, uint32_t n) {
    uint64_t whole = whole_of(parts, n), before = 0;
    canvas_round_rect(w->canvas, r, 7, widgets_free());
    for (uint32_t i = 0; i < n && whole != 0; i++) {
        int32_t from = (int32_t)((double)before / (double)whole * r.w);
        int32_t to = (int32_t)((double)(before + parts[i].weight) / (double)whole * r.w);
        struct canvas_rect part = {r.x + from, r.y, to - from > 1 ? to - from - 1 : 1, r.h};
        before += parts[i].weight;
        if (parts[i].colour != widgets_free()) {
            canvas_round_rect(w->canvas, part, i == 0 || i + 1 == n ? 7 : 2, parts[i].colour);
        }
    }
}

/* One slice from angle `a` to `b` (turns of a circle from twelve o'clock), as a fan of triangles.
 * Each but the last reaches a little into the next, so that no seam shows between them. */
static void slice(const struct widgets *w, float cx, float cy, float radius, double a, double b, canvas_color colour) {
    int steps = (int)ceil((b - a) * PIE_STEPS);
    for (int i = 0; i < steps; i++) {
        double lap = i + 1 < steps ? 0.3 : 0.0;
        double from = (a + (b - a) * i / steps) * TWO_PI, to = (a + (b - a) * (i + 1 + lap) / steps) * TWO_PI;
        float xy[6] = {cx, cy, cx + radius * (float)sin(from), cy - radius * (float)cos(from),
                       cx + radius * (float)sin(to), cy - radius * (float)cos(to)};
        canvas_triangle(w->canvas, xy, colour);
    }
}

void widgets_pie(const struct widgets *w, struct canvas_rect r, const struct widgets_part *parts, uint32_t n) {
    uint64_t whole = whole_of(parts, n), before = 0;
    float cx = (float)r.x + (float)r.w / 2.0f, cy = (float)r.y + (float)r.h / 2.0f, radius = (float)r.w / 2.0f - 6.0f;
    for (uint32_t i = 0; i < n && whole != 0; i++) {
        double a = (double)before / (double)whole, b = (double)(before + parts[i].weight) / (double)whole;
        before += parts[i].weight;
        slice(w, cx, cy, parts[i].chosen ? radius + 6.0f : radius, a, b, parts[i].colour);
    }
    if (whole == 0) {
        slice(w, cx, cy, radius, 0.0, 1.0, widgets_free());
    }
    /* A ring rather than a disc: the hub, where every triangle's point meets, is the card's. */
    canvas_round_rect(w->canvas, (struct canvas_rect){r.x + r.w * 5 / 16, r.y + r.h * 5 / 16, r.w * 3 / 8, r.h * 3 / 8},
                      r.w * 3 / 16, widgets_card());
}

uint32_t widgets_pie_at(struct canvas_rect r, const struct widgets_part *parts, uint32_t n, int32_t x, int32_t y) {
    double dx = x - (r.x + r.w / 2.0), dy = y - (r.y + r.h / 2.0), turn = atan2(dx, -dy) / TWO_PI;
    uint64_t whole = whole_of(parts, n), before = 0;
    if (dx * dx + dy * dy > (r.w / 2.0) * (r.w / 2.0) || whole == 0) {
        return n;
    }
    turn = turn < 0.0 ? turn + 1.0 : turn;
    for (uint32_t i = 0; i < n; i++) {
        before += parts[i].weight;
        if (turn < (double)before / (double)whole) {
            return i;
        }
    }
    return n - 1u;
}

void widgets_busy(const struct widgets *w, struct canvas_rect r, double seconds) {
    double phase = seconds / 1.6 - floor(seconds / 1.6);
    int32_t block = r.w / 4, x = (int32_t)(phase * (r.w + block)) - block;
    int32_t from = x < 0 ? 0 : x, to = x + block > r.w ? r.w : x + block;
    canvas_round_rect(w->canvas, r, r.h / 2, widgets_free());
    if (to - from > r.h) {
        canvas_round_rect(w->canvas, (struct canvas_rect){r.x + from, r.y, to - from, r.h}, r.h / 2, widgets_accent());
    }
}

void widgets_drive(const struct widgets *w, struct canvas_rect r, bool removable, canvas_color colour) {
    struct canvas_rect body = {r.x + r.w / 8, r.y + r.h / 4, r.w * 3 / 4, r.h / 2};
    canvas_color light = canvas_rgba(255, 255, 255, 215);
    if (removable) {
        struct canvas_rect plug = {r.x + r.w * 11 / 16, r.y + r.h * 3 / 8, r.w / 4, r.h / 4};
        body.w = r.w * 9 / 16;
        canvas_round_rect(w->canvas, plug, 2, look_grey());
    }
    canvas_round_rect(w->canvas, body, r.w / 10 + 1, colour);
    canvas_round_rect(w->canvas, (struct canvas_rect){body.x + body.w / 8, body.y + body.h * 5 / 8, body.w / 6 + 1,
                                                    body.h / 6 + 1}, 1, light);
}
