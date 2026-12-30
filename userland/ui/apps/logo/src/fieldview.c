#include "fieldview.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "shapes.h"

#define PAPER 0xffffffffu
#define GRID_INK 0xffe4ecf4u
#define AXIS_INK 0xffc5d3e2u
#define SHELL 0x3f9b4fu
#define SHELL_DARK 0x2c7a3bu
#define SHELL_LIGHT 0x7cc66bu
#define SKIN 0x8fcf6eu
#define EYE 0x1c1c1cu
#define DEGREES 0.017453292519943295f
#define SIZE 1.25f /* the turtle is laid out about 34 steps long and drawn this much larger */

bool fieldview_begin(struct fieldview *v, int32_t width, int32_t height) {
    *v = (struct fieldview){.picture = {NULL, width, height, width}};
    if (width <= 0 || height <= 0) {
        return false;
    }
    v->picture.px = malloc((size_t)width * (size_t)height * 4u);
    if (v->picture.px == NULL) {
        return false;
    }
    fieldview_clear(v);
    return true;
}

void fieldview_end(struct fieldview *v) {
    free(v->picture.px);
    v->picture.px = NULL;
}

/* The grid's lines: one every FIELDVIEW_GRID steps from the middle, the two through the middle a little darker. */
static void draw_grid(struct fieldview *v) {
    int32_t w = v->picture.width, h = v->picture.height;
    for (int32_t x = w / 2 % FIELDVIEW_GRID; x < w; x += FIELDVIEW_GRID) {
        canvas_fill(&v->picture, (struct canvas_rect){x, 0, 1, h}, x == w / 2 ? AXIS_INK : GRID_INK);
    }
    for (int32_t y = h / 2 % FIELDVIEW_GRID; y < h; y += FIELDVIEW_GRID) {
        canvas_fill(&v->picture, (struct canvas_rect){0, y, w, 1}, y == h / 2 ? AXIS_INK : GRID_INK);
    }
}

void fieldview_clear(struct fieldview *v) {
    canvas_fill(&v->picture, (struct canvas_rect){0, 0, v->picture.width, v->picture.height}, PAPER);
    if (v->grid) {
        draw_grid(v);
    }
    v->drawn = 0;
}

void fieldview_pixel(const struct fieldview *v, double x, double y, int32_t *px, int32_t *py) {
    double sx = v->picture.width / 2.0 + x, sy = v->picture.height / 2.0 - y;
    *px = (int32_t)lround(fmax(-1e6, fmin(1e6, sx)));
    *py = (int32_t)lround(fmax(-1e6, fmin(1e6, sy)));
}

struct canvas_rect fieldview_union(struct canvas_rect a, struct canvas_rect b) {
    int32_t x, y;
    if (a.w <= 0 || a.h <= 0) {
        return b;
    }
    if (b.w <= 0 || b.h <= 0) {
        return a;
    }
    x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
    return (struct canvas_rect){x, y, (a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w) - x,
                                (a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h) - y};
}

/* One thing the turtle drew put on a canvas of the picture's size; the part it touched. */
static struct canvas_rect put(const struct fieldview *v, struct canvas *on, const struct turtle_segment *s) {
    struct draw_pen pen = {.size = s->size, .color = shape_rgb(s->colour)};
    struct draw_point a, b;
    fieldview_pixel(v, s->x1, s->y1, &a.x, &a.y);
    fieldview_pixel(v, s->x2, s->y2, &b.x, &b.y);
    if (s->mark == MARK_FILL) {
        (void)draw_flood(on, a, pen.color);
        return (struct canvas_rect){0, 0, on->width, on->height};
    }
    draw_line(on, a, b, &pen);
    return draw_bounds(on, a, b, pen.size);
}

void fieldview_draw_line(const struct fieldview *v, struct canvas *frame, const struct turtle_segment *line) {
    (void)put(v, frame, line);
}

struct canvas_rect fieldview_catch_up(struct fieldview *v, const struct turtle *t, uint32_t upto) {
    struct canvas_rect changed = {0, 0, 0, 0};
    if (v->wiped != t->wiped || v->drawn > t->segments) {
        fieldview_clear(v);
        v->wiped = t->wiped;
        changed = (struct canvas_rect){0, 0, v->picture.width, v->picture.height};
    }
    upto = upto > t->segments ? t->segments : upto;
    for (; v->drawn < upto; v->drawn++) {
        changed = fieldview_union(changed, put(v, &v->picture, &t->segment[v->drawn]));
    }
    return changed;
}

void fieldview_set_grid(struct fieldview *v, bool grid, const struct turtle *t) {
    v->grid = grid;
    fieldview_clear(v);
    v->wiped = t->wiped;
    (void)fieldview_catch_up(v, t, t->segments);
}

struct canvas_rect fieldview_turtle_box(const struct fieldview *v, double x, double y) {
    int32_t px, py;
    fieldview_pixel(v, x, y, &px, &py);
    return canvas_clip(&v->picture, (struct canvas_rect){px - FIELDVIEW_TURTLE / 2, py - FIELDVIEW_TURTLE / 2, FIELDVIEW_TURTLE,
                                                         FIELDVIEW_TURTLE});
}

/* Where a part of the turtle lies on the screen: `ahead` steps toward its head and `aside` to its right. */
static struct shape_point part_at(struct shape_point middle, float heading, float ahead, float aside) {
    float sn = sinf(heading * DEGREES) * SIZE, cs = cosf(heading * DEGREES) * SIZE;
    return (struct shape_point){middle.x + ahead * sn + aside * cs, middle.y - ahead * cs + aside * sn};
}

/* Four legs and a tail, under the shell. */
static void draw_limbs(struct canvas *frame, struct shape_point middle, float heading) {
    static const float legs[4][3] = {{9, -9, -40}, {9, 9, 40}, {-8, -9, 40}, {-8, 9, -40}};
    struct shape_point tail_tip = part_at(middle, heading, -17, 0), tail_l = part_at(middle, heading, -10, -3),
                       tail_r = part_at(middle, heading, -10, 3);
    const struct shape_point tail[3] = {tail_tip, tail_l, tail_r};
    for (uint32_t i = 0; i < 4u; i++) {
        struct shape_point leg = part_at(middle, heading, legs[i][0], legs[i][1]);
        shape_ellipse(frame, leg.x, leg.y, 3.6f * SIZE, 5.6f * SIZE, heading + legs[i][2], shape_rgb(SKIN));
    }
    shape_polygon(frame, tail, 3, shape_rgb(SKIN));
}

/* The head with its two eyes, ahead of the shell: it shows the way the turtle goes. */
static void draw_head(struct canvas *frame, struct shape_point middle, float heading) {
    struct shape_point head = part_at(middle, heading, 15, 0), left = part_at(middle, heading, 17, -3),
                       right = part_at(middle, heading, 17, 3);
    shape_ellipse(frame, head.x, head.y, 5.2f * SIZE, 6.4f * SIZE, heading, shape_rgb(SKIN));
    shape_ellipse(frame, left.x, left.y, 1.3f * SIZE, 1.3f * SIZE, 0.0f, shape_rgb(EYE));
    shape_ellipse(frame, right.x, right.y, 1.3f * SIZE, 1.3f * SIZE, 0.0f, shape_rgb(EYE));
}

/* The shell, and on it a dot of the pen's colour: full when the pen is down, a ring when it is up. */
static void draw_shell(struct canvas *frame, struct shape_point middle, const struct fieldview_pose *pose) {
    float heading = (float)pose->heading;
    shape_ellipse(frame, middle.x, middle.y, 10.5f * SIZE, 12.5f * SIZE, heading, shape_rgb(SHELL_DARK));
    shape_ellipse(frame, middle.x, middle.y, 8.6f * SIZE, 10.6f * SIZE, heading, shape_rgb(SHELL));
    shape_ellipse(frame, middle.x, middle.y, 5.6f * SIZE, 6.8f * SIZE, heading, shape_rgb(SHELL_LIGHT));
    shape_ellipse(frame, middle.x, middle.y, 3.6f * SIZE, 3.6f * SIZE, 0.0f, shape_rgb(pose->colour));
    if (!pose->pen_down) {
        shape_ellipse(frame, middle.x, middle.y, 2.0f * SIZE, 2.0f * SIZE, 0.0f, shape_rgb(SHELL_LIGHT));
    }
}

void fieldview_draw_turtle(const struct fieldview *v, struct canvas *frame, const struct fieldview_pose *pose) {
    struct shape_point middle = {(float)(v->picture.width / 2.0 + pose->x), (float)(v->picture.height / 2.0 - pose->y)};
    if (pose->hidden || fabs(pose->x) > 1e5 || fabs(pose->y) > 1e5) {
        return;
    }
    draw_limbs(frame, middle, (float)pose->heading);
    draw_head(frame, middle, (float)pose->heading);
    draw_shell(frame, middle, pose);
}
