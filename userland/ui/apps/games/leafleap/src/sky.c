/* The sky behind the beanstalk: its colours from the view's foot to its
 * top, the sun or the moon, stars, clouds that pass more slowly than the
 * leaves, rain, and at the foot of it all the meadow. And the mist that
 * rises in front of everything. */
#include "effects.h"
#include "painting.h"

#define BAND 14     /* rows of one colour in the sky */
#define STARS 48u
#define CLOUDS 6u
#define DROPS 56u
#define FLOWERS 9
#define MIST_BANDS 7
#define MIST_BAND 11

/* A number that is always the same for the same thing: where a star, a cloud, a drop stands. */
static uint32_t place(uint32_t thing, uint32_t salt) {
    uint32_t mixed = (thing + 1u) * 2654435761u ^ salt * 40503u;
    return (mixed ^ mixed >> 15) * 2246822519u >> 8;
}

static void paint_the_colours(const struct painting *p) {
    for (int32_t y = 0; y < PAINTING_H; y += BAND) {
        struct weather_rgb colour = weather_mix(p->palette.sky_high, p->palette.sky_low, y * 256 / PAINTING_H);
        canvas_fill(p->c, (struct canvas_rect){0, y, PAINTING_W, BAND}, painting_colour(colour, 255));
    }
}

/* The sun by day, and by night the moon: a pale disc with the sky's own colour laid over one side of it. */
static void paint_the_lights(const struct painting *p) {
    uint8_t sun = p->palette.sun, moon = p->palette.stars;
    if (sun != 0) {
        painting_oval(p->c, PAINTING_W - 76, 84, 46, 46, canvas_rgba(255, 244, 190, (uint8_t)(sun / 4)));
        painting_oval(p->c, PAINTING_W - 76, 84, 30, 30, canvas_rgba(255, 232, 140, sun));
    }
    if (moon != 0) {
        painting_oval(p->c, 78, 96, 25, 25, canvas_rgba(244, 244, 226, moon));
        painting_oval(p->c, 89, 89, 21, 21, painting_colour(p->palette.sky_high, moon));
    }
}

/* The stars: each twinkles in its own time, and they sink a little as the climb goes up. */
static void paint_the_stars(const struct painting *p) {
    int32_t sunk = p->g->foot / 256 / 10;
    for (uint32_t star = 0; star < STARS && p->palette.stars != 0; star++) {
        int32_t x = (int32_t)(place(star, 1) % (uint32_t)PAINTING_W);
        int32_t y = (int32_t)((place(star, 2) + (uint32_t)(sunk < 0 ? 0 : sunk)) % (uint32_t)PAINTING_H);
        int32_t twinkle = 130 + painting_swing(p->g->ticks + star * 17u, 64, 125);
        int32_t size = star % 5u == 0 ? 3 : 2;
        canvas_fill_over(p->c, (struct canvas_rect){x, y, size, size},
                         canvas_rgba(255, 250, 226, (uint8_t)(twinkle * p->palette.stars / 255)));
    }
}

/* A cloud: three ovals. */
static void paint_a_cloud(const struct painting *p, int32_t x, int32_t y) {
    canvas_color colour = painting_colour(p->palette.cloud, 210);
    painting_oval(p->c, x - 24, y + 6, 26, 11, colour);
    painting_oval(p->c, x + 26, y + 5, 28, 12, colour);
    painting_oval(p->c, x, y, 38, 16, colour);
}

/* The clouds drift to the right, and go down past the view two fifths as fast as the leaves. */
static void paint_the_clouds(const struct painting *p) {
    uint32_t sunk = (uint32_t)((p->g->foot + LEAFLEAP_MEADOW) / 256 * 2 / 5);
    for (uint32_t cloud = 0; cloud < CLOUDS; cloud++) {
        uint32_t across = (place(cloud, 3) + p->g->ticks / 6u) % (uint32_t)(PAINTING_W + 160);
        uint32_t down = (place(cloud, 4) + sunk) % (uint32_t)(PAINTING_H + 120);
        paint_a_cloud(p, (int32_t)across - 80, (int32_t)down - 60);
    }
}

static void paint_the_rain(const struct painting *p) {
    canvas_color colour = canvas_rgba(214, 226, 246, (uint8_t)(p->palette.rain * 150 / 255));
    for (uint32_t drop = 0; drop < DROPS && p->palette.rain != 0; drop++) {
        int32_t x = (int32_t)((place(drop, 5) + p->g->ticks * 3u) % (uint32_t)PAINTING_W);
        int32_t y = (int32_t)((place(drop, 6) + p->g->ticks * 19u) % (uint32_t)PAINTING_H);
        canvas_fill_over(p->c, (struct canvas_rect){x, y, 2, 10}, colour);
    }
}

/* The meadow's flowers: a ring of petals and a middle, in three colours. */
static void paint_the_flowers(const struct painting *p, int32_t ground) {
    static const struct weather_rgb petal[3] = {{255, 255, 255}, {255, 226, 110}, {250, 170, 200}};
    for (int32_t flower = 0; flower < FLOWERS; flower++) {
        int32_t x = 26 + flower * 52 + flower % 2 * 14, y = ground + 14 + flower % 3 * 12;
        painting_oval(p->c, x, y, 5, 5, painting_colour(petal[flower % 3], 255));
        painting_oval(p->c, x, y, 2, 2, canvas_rgba(240, 150, 40, 255));
    }
}

/* The meadow the beanstalk grows from, while the view still reaches down to it: two hills behind, the grass, flowers. */
static void paint_the_meadow(const struct painting *p) {
    int32_t ground = painting_row(p, 0);
    if (ground >= PAINTING_H + 40) {
        return;
    }
    painting_oval(p->c, 104, ground + 34, 190, 64, canvas_rgba(128, 196, 104, 255));
    painting_oval(p->c, 392, ground + 40, 176, 62, canvas_rgba(110, 184, 96, 255));
    canvas_fill(p->c, (struct canvas_rect){0, ground, PAINTING_W, PAINTING_H - ground}, canvas_rgba(88, 172, 74, 255));
    canvas_fill(p->c, (struct canvas_rect){0, ground, PAINTING_W, 4}, canvas_rgba(132, 206, 100, 255));
    paint_the_flowers(p, ground);
}

void sky_paint(const struct painting *p) {
    paint_the_colours(p);
    paint_the_lights(p);
    paint_the_stars(p);
    paint_the_clouds(p);
    paint_the_rain(p);
    paint_the_meadow(p);
}

void mist_paint(const struct painting *p) {
    if (leafleap_mist_at(p->g->reached) == 0) {
        return;
    }
    for (int32_t band = 0; band < MIST_BANDS; band++) {
        struct canvas_rect rows = {0, PAINTING_H - (MIST_BANDS - band) * MIST_BAND, PAINTING_W, MIST_BAND};
        canvas_fill_over(p->c, rows, painting_colour(p->palette.mist, (uint8_t)(34 + band * 30)));
    }
    for (uint32_t puff = 0; puff < 4u; puff++) {
        int32_t x = (int32_t)((place(puff, 7) + p->g->ticks / 2u) % (uint32_t)(PAINTING_W + 200)) - 100;
        painting_oval(p->c, x, PAINTING_H - MIST_BANDS * MIST_BAND, 70, 14, painting_colour(p->palette.mist, 110));
    }
}
