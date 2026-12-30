#include "turtle.h"

#include <math.h>

#define DEGREES (3.14159265358979323846 / 180.0)

static double clamp(double v, double limit) {
    if (!(v == v)) {
        return 0.0;
    }
    return v > limit ? limit : v < -limit ? -limit : v;
}

void turtle_begin(struct turtle *t, struct turtle_segment *segment, uint32_t room) {
    *t = (struct turtle){.pen_down = true, .shown = true, .colour = 0x1c1c1cu, .size = 2, .segment = segment, .room = room};
}

/* Whether the line from (x1, y1) to where the turtle stands is one of the last two drawn, in either
 * direction and with the same pen: walking a line forth and back again and again adds nothing. */
static bool drawn_just_now(const struct turtle *t, float x1, float y1) {
    float x2 = (float)t->x, y2 = (float)t->y;
    for (uint32_t back = 1; back <= 2 && back <= t->segments; back++) {
        const struct turtle_segment *s = &t->segment[t->segments - back];
        bool same_way = s->x1 == x1 && s->y1 == y1 && s->x2 == x2 && s->y2 == y2;
        bool other_way = s->x1 == x2 && s->y1 == y2 && s->x2 == x1 && s->y2 == y1;
        if (s->mark == MARK_LINE && s->colour == t->colour && s->size == t->size && (same_way || other_way)) {
            return true;
        }
    }
    return false;
}

/* One more thing drawn; a line just drawn is not added twice. False when the list is full. */
static bool add(struct turtle *t, double x1, double y1, enum turtle_mark mark) {
    if (mark == MARK_LINE && drawn_just_now(t, (float)x1, (float)y1)) {
        return true;
    }
    if (t->segments >= t->room) {
        return false;
    }
    t->segment[t->segments++] = (struct turtle_segment){(float)x1, (float)y1, (float)t->x, (float)t->y, t->colour, t->size,
                                                        (uint8_t)mark};
    return true;
}

bool turtle_go(struct turtle *t, double x, double y) {
    double from_x = t->x, from_y = t->y;
    t->x = clamp(x, TURTLE_REACH);
    t->y = clamp(y, TURTLE_REACH);
    if (!t->pen_down || (t->x == from_x && t->y == from_y)) {
        return true;
    }
    return add(t, from_x, from_y, MARK_LINE);
}

bool turtle_forward(struct turtle *t, double distance) {
    double d = clamp(distance, TURTLE_STEP_MAX);
    return turtle_go(t, t->x + d * sin(t->heading * DEGREES), t->y + d * cos(t->heading * DEGREES));
}

void turtle_face(struct turtle *t, double heading) {
    double h = fmod(clamp(heading, 1e9), 360.0);
    t->heading = h < 0.0 ? h + 360.0 : h;
}

void turtle_turn(struct turtle *t, double degrees) {
    turtle_face(t, t->heading + clamp(degrees, 1e9));
}

bool turtle_home(struct turtle *t) {
    bool drawn = turtle_go(t, 0.0, 0.0);
    t->heading = 0.0;
    return drawn;
}

void turtle_clean(struct turtle *t) {
    t->segments = 0;
    t->wiped++;
}

bool turtle_fill(struct turtle *t) {
    return add(t, t->x, t->y, MARK_FILL);
}

void turtle_pen_size(struct turtle *t, double size) {
    double s = clamp(size, 1e6);
    t->size = (uint8_t)(s < 1.0 ? 1.0 : s > TURTLE_PEN_MAX ? TURTLE_PEN_MAX : s);
}
