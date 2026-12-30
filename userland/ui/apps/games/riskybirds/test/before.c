#include "before.h"

#include "effects.h"
#include "look.h"

static uint32_t operations;

static void bird(struct canvas *c, float x, float y, canvas_color colour) {
    const float body[6] = {x + 9.0f, y, x - 7.0f, y - 3.0f, x - 7.0f, y + 3.0f};
    const float wing[6] = {x + 2.0f, y, x - 5.0f, y, x - 3.0f, y - 8.0f};
    canvas_triangle(c, body, colour);
    canvas_triangle(c, wing, colour);
    operations += 2;
}

static void wave(struct canvas *c, const struct riskybirds_thing *t) {
    const float water = (float)(RISKYBIRDS_WATER / 256), left = (float)t->x / 256.0f, right = (float)(t->x + t->width) / 256.0f;
    const float swell[6] = {left, water, (left + right) / 2.0f, water - (float)t->height / 256.0f, right, water};
    canvas_triangle(c, swell, look_grey());
    operations++;
}

static void reed(struct canvas *c, const struct riskybirds_thing *t) {
    int32_t x = t->x / 256, w = t->width / 256, top = (RISKYBIRDS_WATER - t->height) / 256;
    canvas_fill_over(c, (struct canvas_rect){x + w / 2 - 1, top, 2, t->height / 256}, look_ink());
    canvas_round_rect(c, (struct canvas_rect){x, top, w, 18}, w / 2, look_ink());
    operations += 2;
}

static void gust(struct canvas *c, const struct riskybirds_thing *t) {
    struct canvas_rect band = {t->x / 256, t->y / 256, t->width / 256, t->height / 256};
    float middle = (float)band.y + (float)band.h / 2.0f, tip = t->push < 0 ? -7.0f : 7.0f;
    canvas_round_rect(c, band, 12, look_field(60));
    operations++;
    for (int32_t x = band.x + 24; x < band.x + band.w - 12; x += 48) {
        const float mark[6] = {(float)x - 7.0f, middle - tip, (float)x + 7.0f, middle - tip, (float)x, middle + tip};
        canvas_triangle(c, mark, look_grey());
        operations++;
    }
}

static void thing(struct canvas *c, const struct riskybirds_thing *t) {
    if (t->kind == RISKYBIRDS_WAVE) {
        wave(c, t);
    } else if (t->kind == RISKYBIRDS_REED) {
        reed(c, t);
    } else if (t->kind == RISKYBIRDS_GUST) {
        gust(c, t);
    } else if (t->kind == RISKYBIRDS_STRAY) {
        bird(c, (float)t->x / 256.0f, (float)t->y / 256.0f, look_grey());
    }
}

static void water(struct canvas *c) {
    int32_t surface = RISKYBIRDS_WATER / 256, skim = RISKYBIRDS_SKIM / 256;
    canvas_fill_over(c, (struct canvas_rect){0, RISKYBIRDS_HAVEN / 256, c->width, 1}, look_field(90));
    canvas_fill_over(c, (struct canvas_rect){0, skim, c->width, surface - skim}, look_field(30));
    canvas_fill_over(c, (struct canvas_rect){0, surface, c->width, c->height - surface}, look_field(150));
    operations += 3;
}

uint32_t before_paint(struct canvas *field, const struct riskybirds *run) {
    operations = 1;
    canvas_fill(field, (struct canvas_rect){0, 0, field->width, field->height}, 0);
    water(field);
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        thing(field, &run->thing[i]);
    }
    for (uint32_t i = run->followers; i-- > 0;) {
        struct riskybirds_point at = riskybirds_follower(run, i);
        bird(field, (float)at.x / 256.0f, (float)at.y / 256.0f, look_ink());
    }
    bird(field, (float)RISKYBIRDS_LEADER_X / 256.0f, (float)run->y / 256.0f, look_ink());
    return operations;
}
