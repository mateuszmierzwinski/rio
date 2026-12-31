/* Kip, the quokka: round, brown, small ears, a pale muzzle and the smile
 * quokkas are known for. Kip stretches going up, spreads coming down, ducks
 * in a crouch, and at a climb's end floats back down under a seed's
 * parachute. */
#include "effects.h"
#include "painting.h"

#define FLOAT_ROW 210 /* where Kip hangs once the parachute has come down into the view: over the end's card */
#define FLOAT_A_STEP 4
#define PX(n) LEAFLEAP_PX(n)

static const struct weather_rgb fur = {172, 122, 74}, dark = {120, 80, 46}, pale = {232, 204, 160}, ink = {52, 34, 24};

/* How Kip stands: where the feet are in the field, which way Kip looks, and the body's size. */
struct pose {
    int32_t x, y;
    int32_t facing;
    int32_t wide, tall;
    bool arms_up;
};

static canvas_color solid(struct weather_rgb colour) {
    return painting_colour(colour, 255);
}

/* The tail behind, the two feet, the body and its pale front. */
static void paint_the_body(struct canvas *c, const struct pose *k) {
    int32_t middle = k->y - 3 - k->tall / 2;
    canvas_round_rect(c, (struct canvas_rect){k->x - k->facing * 15 - 7, k->y - 9, 14, 5}, 2, solid(dark));
    painting_oval(c, k->x - 6, k->y - 2, 6, 3, solid(dark));
    painting_oval(c, k->x + 6, k->y - 2, 6, 3, solid(dark));
    painting_oval(c, k->x, middle, k->wide / 2, k->tall / 2, solid(fur));
    painting_oval(c, k->x + k->facing * 2, middle + 2, k->wide / 2 - 4, k->tall / 2 - 4, solid(pale));
}

/* The arm on the near side: down at Kip's side, or thrown up in a hop. */
static void paint_the_arm(struct canvas *c, const struct pose *k) {
    int32_t shoulder = k->y - 3 - k->tall * 2 / 3;
    struct canvas_rect arm = {k->x + k->facing * 6 - 2, k->arms_up ? shoulder - 9 : shoulder, 5, 10};
    canvas_round_rect(c, arm, 2, solid(dark));
}

/* The face on a head whose middle is (x, y): the muzzle, the nose, an eye with its light, a cheek, the smile. */
static void paint_the_face(struct canvas *c, int32_t x, int32_t y, int32_t facing) {
    painting_oval(c, x + facing * 6, y + 2, 5, 4, solid(pale));
    painting_oval(c, x + facing * 9, y + 1, 2, 2, solid(ink));
    painting_oval(c, x + facing * 3, y - 2, 2, 2, solid(ink));
    canvas_fill_over(c, (struct canvas_rect){x + facing * 3, y - 3, 1, 1}, canvas_rgba(255, 255, 255, 255));
    painting_oval(c, x + facing, y + 3, 2, 2, canvas_rgba(244, 160, 150, 170));
    canvas_fill_over(c, (struct canvas_rect){x + facing * 6 - 2, y + 5, 5, 1}, solid(ink));
}

/* The head on the body, a little ahead of it: two round ears, pink inside, and the face. */
static void paint_the_head(struct canvas *c, const struct pose *k) {
    int32_t x = k->x + k->facing * 4, y = k->y - 3 - k->tall - 5;
    for (int32_t side = -1; side <= 1; side += 2) {
        painting_oval(c, x + side * 7, y - 8, 4, 4, solid(dark));
        painting_oval(c, x + side * 7, y - 8, 2, 2, canvas_rgba(240, 180, 170, 255));
    }
    painting_oval(c, x, y, 10, 9, solid(fur));
    paint_the_face(c, x, y, k->facing);
}

static void paint_kip(struct canvas *c, const struct pose *k) {
    paint_the_body(c, k);
    paint_the_head(c, k);
    paint_the_arm(c, k);
}

/* The parachute Kip floats down under: a seed's stalk held in the paw, and its tuft of down above. */
static void paint_the_parachute(struct canvas *c, const struct pose *k) {
    int32_t x = k->x + k->facing * 6, top = k->y - 3 - k->tall - 44;
    canvas_fill_over(c, (struct canvas_rect){x, top, 2, 44 - k->tall / 3}, canvas_rgba(246, 244, 230, 255));
    for (int32_t puff = -3; puff <= 3; puff++) {
        int32_t lift = puff < 0 ? -puff : puff;
        painting_oval(c, x + puff * 7, top - 8 + lift * 3, 6, 6, canvas_rgba(255, 255, 250, 225));
    }
}

/* Kip while the climb goes on: at the feet's place, taller going up, wider coming down, low in a crouch. */
static struct pose pose_in_the_climb(const struct painting *p) {
    const struct leafleap *g = p->g;
    struct pose k = {.x = g->x / 256, .y = painting_row(p, g->h), .facing = g->facing, .wide = 24, .tall = 26};
    if (g->crouch) {
        k.wide = 30, k.tall = 17;
    } else if (g->standing < 0 && g->vh > PX(3)) {
        k.wide = 21, k.tall = 30, k.arms_up = true;
    } else if (g->standing < 0 && g->vh < -PX(3)) {
        k.wide = 27, k.tall = 23, k.arms_up = true;
    }
    return k;
}

/* Kip after the climb: coming down into the view under the parachute, swaying, and hanging there. */
static struct pose pose_afloat(const struct painting *p) {
    const struct leafleap *g = p->g;
    int32_t down = (int32_t)g->over_steps * FLOAT_A_STEP - 20;
    return (struct pose){.x = g->x / 256 - 8 + painting_swing(g->over_steps, 60, 16), .y = down < FLOAT_ROW ? down : FLOAT_ROW,
                         .facing = g->facing, .wide = 24, .tall = 26, .arms_up = true};
}

void kip_paint(const struct painting *p) {
    struct pose k = p->g->over ? pose_afloat(p) : pose_in_the_climb(p);
    if (p->g->over) {
        paint_the_parachute(p->c, &k);
    }
    paint_kip(p->c, &k);
}
