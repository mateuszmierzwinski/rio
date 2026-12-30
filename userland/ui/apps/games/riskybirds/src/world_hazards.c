/* world_hazards: what the flock flies among, drawn exactly where the rules
 * have it: the bands of wind, the swells standing out of the water, the
 * reeds. A swell is the triangle the rules test, lit on the side towards the
 * sun or the moon; a reed sways only as far as its own width. */
#include "brush.h"
#include "painting.h"
#include "scenery.h"

#define CREST 5       /* rows of foam on a swell's top */
#define FOOT 9        /* rows of each of the two steps by which a swell's foot takes the water's colour */
#define REED_JOINTS 4 /* a reed's stalk is drawn in this many lengths, each swaying more than the one below */
#define STREAKS 6u
#define MARK_EVERY 56 /* pixels from one of the wind's marks to the next */

static const struct palette_rgb lifting = {186, 236, 255}, pressing = {255, 208, 164};

static canvas_color of(const struct painting *p, uint32_t which, uint8_t alpha) {
    return brush_colour(p->palette.colour[which], alpha);
}

static int32_t px(int32_t length) {
    return length / 256;
}

/* ── the wind ──────────────────────────────────────────────────────────── */

/* The wind's streaks: thin lines running through the band faster than anything else. */
static void paint_the_streaks(const struct painting *p, struct canvas_rect band, canvas_color colour, uint32_t grain) {
    for (uint32_t i = 0; i < STREAKS && band.w > 40; i++) {
        uint32_t own = scenery_hash(grain, 0x57eau, i);
        int32_t along = (int32_t)((own + p->scene->clock * (5u + i)) % (uint32_t)(band.w - 30));
        int32_t down = 6 + (int32_t)((own >> 12) % (uint32_t)(band.h - 11));
        brush_over(p->c, (struct canvas_rect){band.x + band.w - 30 - along, band.y + down, 22 + (int32_t)(own >> 28), 1}, colour);
    }
}

/* The wind's marks: arrowheads that point the way it pushes, and move that way through the band. */
static void paint_the_marks(const struct painting *p, struct canvas_rect band, canvas_color colour, int32_t push) {
    float way = push < 0 ? -1.0f : 1.0f;
    int32_t travel = (int32_t)(p->scene->clock % 40u) * (band.h - 24) / 40;
    float middle = (float)band.y + 12.0f + (float)(push < 0 ? band.h - 24 - travel : travel);
    for (int32_t x = band.x + 28; x < band.x + band.w - 14; x += MARK_EVERY) {
        const float mark[6] = {(float)x - 7.0f, middle - way * 5.0f, (float)x + 7.0f, middle - way * 5.0f, (float)x,
                               middle + way * 6.0f};
        brush_triangle(p->c, mark, colour);
    }
}

/* A band of wind: cool where it lifts, warm where it presses down; its streaks and its marks. */
static void paint_a_gust(const struct painting *p, const struct riskybirds_thing *t, uint32_t which) {
    struct canvas_rect band = {px(t->x), px(t->y), px(t->width), px(t->height)};
    struct palette_rgb tint = t->push < 0 ? lifting : pressing;
    paint_the_streaks(p, band, brush_colour(tint, 96), which);
    paint_the_marks(p, band, brush_colour(tint, 200), t->push);
}

/* ── the swells ────────────────────────────────────────────────────────── */

/* Where the light comes from: the sun while it is up, else the moon, else the east. */
static int32_t light_from(const struct painting *p) {
    if (p->palette.amount[PALETTE_SUN_Y] < PAINTING_WATER) {
        return p->palette.amount[PALETTE_SUN_X];
    }
    return p->palette.amount[PALETTE_MOON_Y] < PAINTING_WATER ? p->palette.amount[PALETTE_MOON_X] : PAINTING_W;
}

/* A swell's colour on one side, `share` of the way to the water's own. */
static canvas_color wetted(const struct painting *p, uint32_t side, int32_t share) {
    return brush_colour(palette_mix(p->palette.colour[side], p->palette.colour[PALETTE_WATER_TOP], share), 255);
}

/* The swell's body: its own colours above, and towards its foot more and more the water's, out of which it rises. */
static void paint_the_body(const struct painting *p, const struct brush_peak *swell, bool lit_left) {
    uint32_t left = lit_left ? PALETTE_SWELL_LIT : PALETTE_SWELL_SHADE, right = lit_left ? PALETTE_SWELL_SHADE : PALETTE_SWELL_LIT;
    int32_t high = swell->base - swell->top, foot = high > 3 * FOOT ? FOOT : high / 3;
    brush_peak_part(p->c, swell, 0, high - 2 * foot, wetted(p, left, 0), wetted(p, right, 0));
    brush_peak_part(p->c, swell, high - 2 * foot, high - foot, wetted(p, left, 80), wetted(p, right, 80));
    brush_peak_part(p->c, swell, high - foot, high, wetted(p, left, 160), wetted(p, right, 160));
}

/* Foam: a cap on the top, and flecks running down the side towards the light. */
static void paint_the_foam(const struct painting *p, const struct brush_peak *swell, bool lit_left) {
    int32_t high = swell->base - swell->top, foot = lit_left ? swell->left : swell->right;
    struct brush_peak cap = *swell;
    cap.base = swell->top + (high < CREST ? high : CREST);
    cap.left = brush_slope_at(swell->apex, swell->left, cap.base - swell->top, high);
    cap.right = brush_slope_at(swell->apex, swell->right, cap.base - swell->top, high);
    brush_peak(p->c, &cap, of(p, PALETTE_FOAM, 235), of(p, PALETTE_FOAM, 235));
    for (int32_t rows = CREST + 6; rows < high - 2 * FOOT; rows += 22) {
        int32_t edge = brush_slope_at(swell->apex, foot, rows, high);
        brush_over(p->c, (struct canvas_rect){lit_left ? edge + 1 : edge - 6, swell->top + rows, 5, 1}, of(p, PALETTE_FOAM, 150));
    }
}

/* A swell: the triangle the rules test, its side towards the light paler, foam on it, its foot in the water. */
static void paint_a_swell(const struct painting *p, const struct riskybirds_thing *t) {
    struct brush_peak swell = {px(t->x), px(t->x + t->width), PAINTING_WATER, px(t->x + t->width / 2), PAINTING_WATER - px(t->height)};
    bool lit_left = light_from(p) < swell.apex;
    paint_the_body(p, &swell, lit_left);
    paint_the_foam(p, &swell, lit_left);
}

/* ── the reeds ─────────────────────────────────────────────────────────── */

/* How far a reed's top leans just now, in pixels: two either way at the most, each reed in its own time. */
static int32_t lean_of(const struct painting *p, uint32_t which) {
    return scenery_wave(p->scene->clock * 14u + which * 173u) * 2 / SCENERY_WAVE_WHOLE;
}

/* A reed: a stalk that sways more the higher it is, a leaf, and its head. */
static void paint_a_reed(const struct painting *p, const struct riskybirds_thing *t, uint32_t which) {
    int32_t x = px(t->x) + px(t->width) / 2, tall = px(t->height), top = PAINTING_WATER - tall, lean = lean_of(p, which);
    canvas_color head = brush_colour(palette_mix(p->palette.colour[PALETTE_REED], p->palette.colour[PALETTE_GLOW], 110), 255);
    const float leaf[6] = {(float)x, (float)(PAINTING_WATER - tall / 3), (float)x + 1.5f, (float)(PAINTING_WATER - tall / 3 - 6),
                           (float)(x + 9 + lean), (float)(PAINTING_WATER - tall / 3 - 20)};
    for (int32_t joint = 0; joint < REED_JOINTS; joint++) {
        int32_t from = PAINTING_WATER - tall * (joint + 1) / REED_JOINTS, to = PAINTING_WATER - tall * joint / REED_JOINTS;
        brush_over(p->c, (struct canvas_rect){x - 1 + lean * joint / REED_JOINTS, from, 2, to - from}, of(p, PALETTE_REED, 255));
        brush_over(p->c, (struct canvas_rect){x + 1 + lean * joint / REED_JOINTS, from, 1, to - from}, of(p, PALETTE_FOAM, 80));
    }
    brush_triangle(p->c, leaf, of(p, PALETTE_REED, 255));
    brush_round(p->c, (struct canvas_rect){x - 3 + lean, top, 6, 18}, 3, head);
    brush_over(p->c, (struct canvas_rect){x - 2 + lean, top + 3, 1, 11}, of(p, PALETTE_FOAM, 70));
    brush_over(p->c, (struct canvas_rect){x - 5, PAINTING_WATER, 10, 2}, of(p, PALETTE_SWELL_SHADE, 110));
}

/* The wind lies behind the swells and the reeds, which stand in front of it. */
void world_paint_hazards(const struct painting *p) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (p->run->thing[i].kind == RISKYBIRDS_GUST) {
            paint_a_gust(p, &p->run->thing[i], i);
        }
    }
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (p->run->thing[i].kind == RISKYBIRDS_WAVE) {
            paint_a_swell(p, &p->run->thing[i]);
        } else if (p->run->thing[i].kind == RISKYBIRDS_REED) {
            paint_a_reed(p, &p->run->thing[i], i);
        }
    }
}
