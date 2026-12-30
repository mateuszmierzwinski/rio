#include "quokka.h"

#include <math.h>

#include "shapes.h"

#define FUR 0xb9824cu
#define FUR_DARK 0x8f5f33u
#define CREAM 0xf3dfb9u
#define EAR_PINK 0xe9aa9cu
#define DARK 0x3a2a22u
#define WHITE 0xffffffu
#define TEAL 0x1fa39au
#define TEAL_DARK 0x157a73u
#define BLUSH 0xf2a58fu
#define GOLD 0xf5b921u
#define WOOD 0x9a6a3au
#define TONGUE 0xe8706au
#define SHADOW 0xe6d7bcu
#define DEGREES 0.017453292519943295f

/* Where the figure is being drawn: the box's corner, its scale, and how far the head is tilted about the neck. */
struct pen {
    struct canvas *c;
    float x, y, scale;
    float tilt; /* degrees clockwise, applied to what is drawn while it is set */
};

#define NECK_X 70.0f
#define NECK_Y 102.0f

/* A point of the layout as a point of the canvas, tilted about the neck when the head is being drawn. */
static struct shape_point at(const struct pen *p, float x, float y) {
    float cs = cosf(p->tilt * DEGREES), sn = sinf(p->tilt * DEGREES), dx = x - NECK_X, dy = y - NECK_Y;
    return (struct shape_point){p->x + (NECK_X + dx * cs - dy * sn) * p->scale, p->y + (NECK_Y + dx * sn + dy * cs) * p->scale};
}

static void oval(const struct pen *p, struct shape_point middle, struct shape_point radii, uint32_t rgb) {
    struct shape_point m = at(p, middle.x, middle.y);
    shape_ellipse(p->c, m.x, m.y, radii.x * p->scale, radii.y * p->scale, p->tilt, shape_rgb(rgb));
}

static void stroke(const struct pen *p, struct shape_point from, struct shape_point to, float width, uint32_t rgb) {
    struct shape_point a = at(p, from.x, from.y), b = at(p, to.x, to.y);
    shape_line(p->c, a.x, a.y, b.x, b.y, width * p->scale, shape_rgb(rgb));
}

static void curve(const struct pen *p, struct shape_point middle, float radius, struct shape_point from_to, uint32_t rgb) {
    struct shape_point m = at(p, middle.x, middle.y);
    shape_arc(p->c, m.x, m.y, radius * p->scale, from_to.x + p->tilt, from_to.y + p->tilt, 2.4f * p->scale, shape_rgb(rgb));
}

#define P(x, y) ((struct shape_point){(x), (y)})

/* The ground's shadow, the tail, the feet, the body and its cream belly. */
static void draw_body(const struct pen *p) {
    oval(p, P(70, 207), P(46, 7), SHADOW);
    stroke(p, P(98, 190), P(118, 199), 11.0f, FUR_DARK);
    stroke(p, P(118, 199), P(134, 196), 6.0f, FUR_DARK);
    oval(p, P(70, 156), P(41, 46), FUR);
    oval(p, P(70, 164), P(26, 33), CREAM);
    oval(p, P(47, 200), P(16, 8), FUR_DARK);
    oval(p, P(93, 200), P(16, 8), FUR_DARK);
}

/* The bow tie: two wings and a knot. */
static void draw_bow_tie(const struct pen *p) {
    const struct shape_point left[3] = {at(p, 70, 110), at(p, 50, 100), at(p, 50, 121)};
    const struct shape_point right[3] = {at(p, 70, 110), at(p, 90, 100), at(p, 90, 121)};
    shape_polygon(p->c, left, 3, shape_rgb(TEAL));
    shape_polygon(p->c, right, 3, shape_rgb(TEAL));
    oval(p, P(70, 110), P(5.5f, 5.5f), TEAL_DARK);
}

/* An arm from the shoulder to the paw, with the paw a shade darker. */
static void draw_arm(const struct pen *p, struct shape_point shoulder, struct shape_point paw) {
    stroke(p, shoulder, paw, 12.0f, FUR);
    oval(p, paw, P(6.5f, 6.5f), FUR_DARK);
}

/* The arms for a face: one raised with the pointer, both up, or one paw at the chin. */
static void draw_arms(const struct pen *p, enum tutor_face face) {
    if (face == FACE_CHEERING) {
        draw_arm(p, P(40, 128), P(17, 92));
        draw_arm(p, P(100, 128), P(123, 92));
    } else if (face == FACE_PUZZLED) {
        draw_arm(p, P(40, 130), P(36, 162));
    } else {
        draw_arm(p, P(40, 130), P(36, 162));
        stroke(p, P(118, 112), P(136, 70), 3.2f, WOOD);
        oval(p, P(136, 70), P(3.2f, 3.2f), GOLD);
        draw_arm(p, P(100, 130), P(119, 110));
    }
}

/* The head: ears behind it, the round face, the cream muzzle and the nose. */
static void draw_head(const struct pen *p) {
    oval(p, P(35, 36), P(12, 12), FUR);
    oval(p, P(105, 36), P(12, 12), FUR);
    oval(p, P(35, 37), P(6.5f, 6.5f), EAR_PINK);
    oval(p, P(105, 37), P(6.5f, 6.5f), EAR_PINK);
    oval(p, P(70, 62), P(40, 35), FUR);
    oval(p, P(48, 74), P(15, 12), FUR);
    oval(p, P(92, 74), P(15, 12), FUR);
    oval(p, P(70, 78), P(23, 17), CREAM);
    oval(p, P(70, 68), P(8.5f, 6.0f), DARK);
}

static void draw_open_eye(const struct pen *p, float x, float y, float size) {
    oval(p, P(x, y), P(4.6f * size, 5.8f * size), DARK);
    oval(p, P(x - 1.5f, y - 2.2f), P(1.7f * size, 1.7f * size), WHITE);
}

/* Explaining: bright eyes and the wide quokka smile. */
static void draw_explaining_face(const struct pen *p) {
    draw_open_eye(p, 54, 55, 1.0f);
    draw_open_eye(p, 86, 55, 1.0f);
    curve(p, P(70, 68), 15.0f, P(118, 242), DARK);
    oval(p, P(42, 72), P(6, 4.5f), BLUSH);
    oval(p, P(98, 72), P(6, 4.5f), BLUSH);
}

/* Cheering: eyes shut in arcs, mouth open, cheeks glowing, stars about. */
static void draw_cheering_face(const struct pen *p) {
    struct shape_point star_a = at(p, 14, 52), star_b = at(p, 128, 44), star_c = at(p, 112, 12);
    curve(p, P(54, 59), 6.0f, P(-65, 65), DARK);
    curve(p, P(86, 59), 6.0f, P(-65, 65), DARK);
    oval(p, P(70, 83), P(9, 7.5f), DARK);
    oval(p, P(70, 87), P(5.5f, 3.2f), TONGUE);
    oval(p, P(41, 72), P(7, 5), BLUSH);
    oval(p, P(99, 72), P(7, 5), BLUSH);
    shape_star(p->c, star_a.x, star_a.y, 9.0f * p->scale, shape_rgb(GOLD));
    shape_star(p->c, star_b.x, star_b.y, 11.0f * p->scale, shape_rgb(GOLD));
    shape_star(p->c, star_c.x, star_c.y, 7.0f * p->scale, shape_rgb(GOLD));
}

/* Puzzled: one eye wider under a raised brow, a small round mouth, and a question mark beside the head. */
static void draw_puzzled_face(const struct pen *p) {
    struct pen upright = *p;
    upright.tilt = 0.0f;
    draw_open_eye(p, 54, 56, 0.9f);
    draw_open_eye(p, 86, 54, 1.15f);
    stroke(p, P(46, 47), P(59, 45), 2.4f, DARK);
    stroke(p, P(80, 40), P(94, 41), 2.4f, DARK);
    curve(p, P(73, 92), 7.0f, P(-40, 30), DARK);
    draw_arm(&upright, P(100, 134), P(91, 95));
    curve(&upright, P(128, 50), 8.0f, P(-80, 140), GOLD);
    stroke(&upright, P(133, 56), P(128, 65), 2.6f, GOLD);
    oval(&upright, P(128, 73), P(2.4f, 2.4f), GOLD);
}

void quokka_draw(struct canvas *c, struct canvas_rect box, enum tutor_face face) {
    float scale = fminf((float)box.w / QUOKKA_W, (float)box.h / QUOKKA_H);
    struct pen pen = {c, (float)box.x + ((float)box.w - QUOKKA_W * scale) / 2.0f,
                      (float)box.y + ((float)box.h - QUOKKA_H * scale) / 2.0f, scale, 0.0f};
    if (box.w <= 0 || box.h <= 0) {
        return;
    }
    draw_body(&pen);
    draw_arms(&pen, face);
    draw_bow_tie(&pen);
    pen.tilt = face == FACE_PUZZLED ? -9.0f : 0.0f;
    draw_head(&pen);
    if (face == FACE_CHEERING) {
        draw_cheering_face(&pen);
    } else if (face == FACE_PUZZLED) {
        draw_puzzled_face(&pen);
    } else {
        draw_explaining_face(&pen);
    }
}
