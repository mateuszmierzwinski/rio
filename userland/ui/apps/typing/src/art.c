#include "art.h"

#include <math.h>
#include <stddef.h>

#include "effects.h"
#include "keyboard.h"
#include "look.h"

#define PI 3.14159265f
#define FINGER_W 24
#define FINGER_GAP 6
#define HAND_FINGERS 4
#define TINT 70 /* how strongly a key or finger that is not lit shows its colour */

canvas_color art_finger(enum finger finger, uint8_t alpha) {
    struct finger_rgb rgb = fingers_colour(finger);
    return canvas_rgba(rgb.r, rgb.g, rgb.b, alpha);
}

canvas_color art_accent(uint8_t alpha) {
    return canvas_rgba(74, 132, 232, alpha);
}

canvas_color art_good(void) {
    return look_dark() ? canvas_rgba(120, 210, 140, 255) : canvas_rgba(40, 140, 80, 255);
}

canvas_color art_bad(uint8_t alpha) {
    return canvas_rgba(222, 72, 72, alpha);
}

canvas_color art_gold(void) {
    return canvas_rgba(242, 182, 40, 255);
}

void art_words(struct canvas *c, const struct canvas_font *font, struct canvas_rect box, int32_t down, float px,
               const char *words, canvas_color colour) {
    int32_t x = box.x + (box.w - canvas_text_width(font, px, words)) / 2;
    (void)canvas_text(c, font, x, box.y + down, px, words, colour);
}

/* Corner `index` of a star's ten: the points at the radius, the notches between them where a pentagram has them. */
static void star_corner(int32_t cx, int32_t cy, int32_t radius, uint32_t index, float *xy) {
    float reach = index % 2u == 0 ? (float)radius : (float)radius * 0.382f;
    float angle = -PI / 2.0f + (float)index * PI / 5.0f;
    xy[0] = (float)cx + reach * cosf(angle);
    xy[1] = (float)cy + reach * sinf(angle);
}

void art_star(struct canvas *c, int32_t cx, int32_t cy, int32_t radius, canvas_color colour) {
    for (uint32_t point = 0; point < 5u; point++) {
        float xy[6]; /* a point and the two notches across from it: five such triangles are the star */
        star_corner(cx, cy, radius, point * 2u, &xy[0]);
        star_corner(cx, cy, radius, (point * 2u + 3u) % 10u, &xy[2]);
        star_corner(cx, cy, radius, (point * 2u + 7u) % 10u, &xy[4]);
        canvas_triangle(c, xy, colour);
    }
}

void art_button(struct canvas *c, const struct canvas_font *font, struct canvas_rect at, const char *label, bool marked) {
    canvas_round_rect(c, (struct canvas_rect){at.x - 2, at.y - 2, at.w + 4, at.h + 4}, 10,
                      marked ? art_accent(255) : canvas_rgba(150, 156, 172, 110));
    canvas_round_rect(c, at, 8, look_dark() ? canvas_rgba(70, 76, 92, 255) : canvas_rgba(255, 255, 255, 255));
    art_words(c, font, at, at.h / 2 + 5, 15.0f, label, look_ink());
}

/* Whether the aid lights this key. */
static bool is_lit(const struct key_cap *key, const struct aid *aid) {
    switch (key->kind) {
    case KEY_SHIFT_LEFT:
        return aid->shift_left;
    case KEY_SHIFT_RIGHT:
        return aid->shift_right;
    case KEY_TYPES:
    case KEY_SPACE_BAR:
        return keyset_has(&aid->keys, key->base);
    default:
        return false;
    }
}

/* What a key shows: a letter as its capital, another typing key its two signs, a named key its word. */
static void draw_the_legend(struct canvas *c, const struct art_fonts *fonts, const struct key_cap *key, struct canvas_rect at,
                            canvas_color ink) {
    char base[2] = {key->base, '\0'}, upper[2] = {key->shifted, '\0'};
    if (key->kind == KEY_SPACE_BAR) {
        return;
    }
    if (key->kind != KEY_TYPES) {
        (void)canvas_text(c, fonts->ui, at.x + 7, at.y + at.h / 2 + 4, 11.0f, key->name, ink);
    } else if (key->base >= 'a' && key->base <= 'z') {
        art_words(c, fonts->ui, at, at.h / 2 + 6, 16.0f, upper, ink);
    } else {
        (void)canvas_text(c, fonts->ui, at.x + 8, at.y + 17, 12.0f, upper, ink);
        (void)canvas_text(c, fonts->ui, at.x + 8, at.y + at.h - 8, 13.0f, base, ink);
    }
}

/* One key: tinted, or in its finger's full colour when lit; a home key's bump under F and J. */
static void draw_a_key(struct canvas *c, const struct art_fonts *fonts, const struct key_cap *key, struct canvas_rect at,
                       bool lit, bool warn) {
    canvas_color ink = lit ? canvas_rgba(255, 255, 255, 255) : key->kind == KEY_NAMED ? look_grey() : look_ink();
    if (lit && warn) {
        canvas_round_rect(c, (struct canvas_rect){at.x - 3, at.y - 3, at.w + 6, at.h + 6}, 9, art_bad(255));
    }
    canvas_round_rect(c, at, 6, look_field(lit ? 255 : 150));
    if (key->finger < FINGERS) {
        canvas_round_rect(c, at, 6, art_finger(key->finger, lit ? 255 : TINT));
    }
    draw_the_legend(c, fonts, key, at, ink);
    if (key->base == 'f' || key->base == 'j') {
        canvas_round_rect(c, (struct canvas_rect){at.x + at.w / 2 - 6, at.y + at.h - 8, 12, 3}, 1, ink);
    }
}

void art_board(struct canvas *c, const struct art_fonts *fonts, struct canvas_rect at, const struct aid *aid, bool warn) {
    for (uint32_t i = 0; i < KEYBOARD_KEYS; i++) {
        const struct key_cap *key = keyboard_key(i);
        if (key != NULL) {
            draw_a_key(c, fonts, key, keyboard_place(key, at), is_lit(key, aid), warn);
        }
    }
}

/* A finger's colour on a hand: full when the aid lights it, otherwise mixed half into the hand's own shade. Opaque, so
 * shapes laid over each other show no seam. */
static canvas_color finger_paint(const struct aid *aid, enum finger finger) {
    struct finger_rgb rgb = fingers_colour(finger);
    uint32_t base = look_dark() ? 70u : 255u;
    if (aid_lights_finger(aid, finger)) {
        return art_finger(finger, 255);
    }
    return canvas_rgba((uint8_t)((rgb.r * 2u + base * 3u) / 5u), (uint8_t)((rgb.g * 2u + base * 3u) / 5u),
                       (uint8_t)((rgb.b * 2u + base * 3u) / 5u), 255);
}

/* The four fingers, the little finger outermost, each as long as that finger is. */
static void draw_the_fingers(struct canvas *c, struct canvas_rect at, bool left, const struct aid *aid, int32_t palm_top) {
    static const int32_t length[HAND_FINGERS] = {70, 94, 104, 90};
    for (int32_t i = 0; i < HAND_FINGERS; i++) {
        enum finger finger = left ? (enum finger)(FINGER_LEFT_LITTLE + i) : (enum finger)(FINGER_RIGHT_LITTLE - i);
        int32_t step = i * (FINGER_W + FINGER_GAP);
        int32_t x = left ? at.x + step : at.x + at.w - FINGER_W - step;
        canvas_round_rect(c, (struct canvas_rect){x, palm_top - length[i], FINGER_W, length[i] + 20}, FINGER_W / 2,
                          finger_paint(aid, finger));
    }
}

/* The thumb: discs in a row from the palm's inner edge up towards the keys, so it lies at a slant. */
static void draw_the_thumb(struct canvas *c, int32_t edge_x, int32_t palm_top, bool left, canvas_color paint) {
    for (int32_t i = 0; i < 5; i++) {
        int32_t x = left ? edge_x - 22 + i * 6 : edge_x - 4 - i * 6;
        struct canvas_rect disc = {x, palm_top + 52 - i * 8, 26, 26};
        canvas_round_rect(c, disc, 13, paint);
    }
}

void art_hand(struct canvas *c, struct canvas_rect at, bool left, const struct aid *aid) {
    int32_t span = HAND_FINGERS * FINGER_W + (HAND_FINGERS - 1) * FINGER_GAP, palm_top = at.y + 112;
    int32_t palm_x = left ? at.x : at.x + at.w - span;
    canvas_color skin = look_dark() ? canvas_rgba(92, 98, 116, 255) : canvas_rgba(226, 230, 240, 255);
    draw_the_fingers(c, at, left, aid, palm_top);
    draw_the_thumb(c, left ? palm_x + span : palm_x, palm_top, left, finger_paint(aid, left ? FINGER_LEFT_THUMB : FINGER_RIGHT_THUMB));
    canvas_round_rect(c, (struct canvas_rect){palm_x, palm_top, span, at.y + at.h - palm_top - 22}, 30, skin);
    canvas_round_rect(c, (struct canvas_rect){palm_x + 22, at.y + at.h - 50, span - 44, 50}, 12, skin);
}
