/* The beanstalk: its winding stem, and each leaf on a shoot of its own: a
 * plain leaf, a pale one that sways, a dry one that droops as Kip stands on
 * it and drops, and a flower bud. */
#include "effects.h"
#include "painting.h"

#define PIECE 18    /* the stem is drawn in pieces this high */
#define STEM_HALF 8
#define BLADE 13    /* a leaf's thickness */
#define TIP 12      /* how far its point reaches beyond its width */
#define DROP_A_STEP 7 /* a dropped leaf falls this much faster each step */

static const struct weather_rgb pale = {206, 226, 110}, dry = {198, 150, 84}, bud = {244, 126, 170};

/* The stem from just under the view to just over it, in rounded pieces that follow its winding; none below the meadow. */
static void paint_the_stem(const struct painting *p) {
    int32_t foot = p->g->foot / 256, from = foot - foot % PIECE - PIECE;
    canvas_color body = painting_colour(p->palette.stalk, 255);
    canvas_color light = painting_colour(weather_mix(p->palette.stalk, (struct weather_rgb){255, 255, 255}, 70), 255);
    for (int32_t height = from < 0 ? 0 : from; height < foot + PAINTING_H + PIECE; height += PIECE) {
        int32_t x = painting_stem_x(height), y = painting_row(p, height * 256);
        canvas_round_rect(p->c, (struct canvas_rect){x - STEM_HALF, y - PIECE - 5, 2 * STEM_HALF, PIECE + 10}, STEM_HALF, body);
        canvas_round_rect(p->c, (struct canvas_rect){x - STEM_HALF + 3, y - PIECE - 2, 4, PIECE + 4}, 2, light);
    }
}

/* What a leaf is drawn in: its kind's colour, a dry one paler the longer Kip has stood on it. */
static struct weather_rgb colour_of(const struct painting *p, const struct leafleap_leaf *leaf) {
    if (leaf->kind == LEAFLEAP_SWAYING) {
        return weather_mix(p->palette.leaf, pale, 150);
    }
    if (leaf->kind == LEAFLEAP_DRY) {
        return weather_mix(p->palette.leaf, dry, 190 + (int32_t)leaf->stood);
    }
    return p->palette.leaf;
}

/* The row a leaf's top is drawn at: a dry one droops under Kip, and falls faster and faster once it has dropped. */
static int32_t row_of(const struct painting *p, const struct leafleap_leaf *leaf) {
    int32_t fallen = leaf->fell != 0 ? (int32_t)(p->g->ticks - leaf->fell) : 0;
    return painting_row(p, leaf->h) + (int32_t)leaf->stood / 6 + fallen * fallen * DROP_A_STEP / 2;
}

/* The shoot that carries a leaf: from the stem to the leaf's middle, under it. A dropped leaf has left its shoot. */
static void paint_the_shoot(const struct painting *p, const struct leafleap_leaf *leaf) {
    int32_t stem = painting_stem_x(leaf->h / 256), x = leaf->x / 256, y = painting_row(p, leaf->h);
    int32_t left = stem < x ? stem : x, wide = stem < x ? x - stem : stem - x;
    canvas_round_rect(p->c, (struct canvas_rect){left, y + 5, wide + 2, 5}, 2, painting_colour(p->palette.stalk, 255));
}

/* The bud on its leaf: two green sepals and the closed flower between them. */
static void paint_the_bud(const struct painting *p, int32_t x, int32_t y) {
    canvas_color sepal = painting_colour(weather_mix(p->palette.leaf, (struct weather_rgb){20, 60, 20}, 60), 255);
    painting_oval(p->c, x - 8, y - 3, 6, 5, sepal);
    painting_oval(p->c, x + 8, y - 3, 6, 5, sepal);
    painting_oval(p->c, x, y - 10, 11, 11, painting_colour(bud, 255));
    painting_oval(p->c, x - 3, y - 14, 4, 4, canvas_rgba(255, 214, 230, 220));
}

/* The leaf's blade: a rounded bar with a point at the end away from the stem, a light along its top and a shade under it. */
static void paint_the_blade(const struct painting *p, const struct leafleap_leaf *leaf, int32_t y) {
    int32_t x = leaf->x / 256, half = leaf->half / 256, out = x >= painting_stem_x(leaf->h / 256) ? 1 : -1;
    struct weather_rgb colour = colour_of(p, leaf);
    float end = (float)(x + out * (half - 3));
    const float point[6] = {end, (float)y + 1.0f, end + (float)(out * TIP), (float)y + 6.5f, end, (float)(y + BLADE) - 1.0f};
    canvas_round_rect(p->c, (struct canvas_rect){x - half, y, 2 * half, BLADE}, BLADE / 2, painting_colour(colour, 255));
    canvas_triangle(p->c, point, painting_colour(colour, 255));
    canvas_round_rect(p->c, (struct canvas_rect){x - half + 5, y + 2, 2 * half - 10, 3}, 1, canvas_rgba(255, 255, 255, 60));
    canvas_round_rect(p->c, (struct canvas_rect){x - half + 4, y + BLADE - 4, 2 * half - 8, 3}, 1, canvas_rgba(0, 40, 0, 50));
}

static void paint_a_leaf(const struct painting *p, const struct leafleap_leaf *leaf) {
    int32_t y = row_of(p, leaf);
    if (y < -40 || y > PAINTING_H + 20) {
        return;
    }
    if (leaf->fell == 0) {
        paint_the_shoot(p, leaf);
    }
    paint_the_blade(p, leaf, y);
    if (leaf->kind == LEAFLEAP_BUD) {
        paint_the_bud(p, leaf->x / 256, y);
    }
}

void stalk_paint(const struct painting *p) {
    paint_the_stem(p);
    for (uint32_t i = 0; i < LEAFLEAP_LEAVES; i++) {
        if (p->g->leaf[i].number != 0) {
            paint_a_leaf(p, &p->g->leaf[i]);
        }
    }
}
