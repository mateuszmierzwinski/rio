#include "figure.h"

#include <math.h>
#include <string.h>

#define DEGREES (3.14159265358979323846 / 180.0)
#define ALONG 0.005   /* the sine of the angle two lines may differ by and still lie along one another */
#define BESIDE 0.6    /* how far apart they may run, and how wide a gap between them still touches */
#define FAR 1e30
#define SHORTEST 0.05 /* a line shorter than this is no line */
#define LONGEST 1e7   /* nor is one longer than this, or of a length that is no number: the turtle draws none such */
#define SAMPLES 400.0 /* about how many points of a figure's ink are looked at */

static double length_of(const struct figure_line *l) {
    return hypot((double)l->x2 - l->x1, (double)l->y2 - l->y1);
}

/* How far along line `a` (from its first end, in steps) the point lies, and how far beside it. */
static void along_and_beside(const struct figure_line *a, double x, double y, double *along, double *beside) {
    double length = length_of(a), ux = (a->x2 - a->x1) / length, uy = (a->y2 - a->y1) / length;
    *along = (x - a->x1) * ux + (y - a->y1) * uy;
    *beside = fabs((x - a->x1) * uy - (y - a->y1) * ux);
}

/* Line `b` taken into line `a` when both lie along one line and touch or overlap. False when they do not. */
static bool merged(struct figure_line *a, const struct figure_line *b) {
    double la = length_of(a), lb = length_of(b), t1, t2, d1, d2, low, high;
    double cross = ((a->x2 - a->x1) * (b->y2 - b->y1) - (a->y2 - a->y1) * (b->x2 - b->x1)) / (la * lb);
    if (fabs(cross) > ALONG) {
        return false;
    }
    along_and_beside(a, b->x1, b->y1, &t1, &d1);
    along_and_beside(a, b->x2, b->y2, &t2, &d2);
    low = fmin(t1, t2), high = fmax(t1, t2);
    if (d1 > BESIDE || d2 > BESIDE || low > la + BESIDE || high < -BESIDE) {
        return false;
    }
    low = fmin(low, 0.0), high = fmax(high, la);
    *a = (struct figure_line){(float)(a->x1 + (a->x2 - a->x1) * low / la), (float)(a->y1 + (a->y2 - a->y1) * low / la),
                              (float)(a->x1 + (a->x2 - a->x1) * high / la), (float)(a->y1 + (a->y2 - a->y1) * high / la)};
    return true;
}

/* Every later line that lies along line `i` taken into it. Whether any was. */
static bool gather_into(struct figure *f, uint32_t i) {
    bool any = false;
    for (uint32_t j = i + 1u; j < f->lines;) {
        if (merged(&f->line[i], &f->line[j])) {
            f->line[j] = f->line[--f->lines];
            any = true;
        } else {
            j++;
        }
    }
    return any;
}

static void drop_the_short(struct figure *f) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < f->lines; i++) {
        if (length_of(&f->line[i]) >= SHORTEST && length_of(&f->line[i]) <= LONGEST) {
            f->line[kept++] = f->line[i];
        }
    }
    f->lines = kept;
}

void figure_tidy(struct figure *f) {
    bool again = true;
    drop_the_short(f);
    while (again) {
        again = false;
        for (uint32_t i = 0; i < f->lines; i++) {
            again = gather_into(f, i) || again;
        }
    }
}

void figure_from(struct figure *f, const struct turtle_segment *drawn, uint32_t n) {
    f->lines = 0, f->cut = false;
    for (uint32_t i = 0; i < n; i++) {
        if (drawn[i].mark != MARK_LINE) {
            continue;
        }
        if (f->lines >= FIGURE_LINES_MAX) {
            f->cut = true;
            break;
        }
        f->line[f->lines++] = (struct figure_line){drawn[i].x1, drawn[i].y1, drawn[i].x2, drawn[i].y2};
    }
    figure_tidy(f);
}

bool figure_measure(const struct figure *f, struct figure_size *size) {
    double sx = 0.0, sy = 0.0, square = 0.0;
    *size = (struct figure_size){0};
    for (uint32_t i = 0; i < f->lines; i++) {
        double l = length_of(&f->line[i]);
        size->length += l;
        sx += l * (f->line[i].x1 + f->line[i].x2) / 2.0, sy += l * (f->line[i].y1 + f->line[i].y2) / 2.0;
    }
    if (size->length <= 0.0) {
        return false;
    }
    size->x = sx / size->length, size->y = sy / size->length;
    for (uint32_t i = 0; i < f->lines; i++) {
        double ax = f->line[i].x1 - size->x, ay = f->line[i].y1 - size->y, bx = f->line[i].x2 - size->x, by = f->line[i].y2 - size->y;
        square += length_of(&f->line[i]) * (ax * ax + ay * ay + ax * bx + ay * by + bx * bx + by * by) / 3.0;
    }
    size->spread = sqrt(square / size->length);
    return true;
}

/* One point placed. */
static void place_point(const struct figure_placing *p, float *x, float *y) {
    double px = (*x - p->x) * (p->flip ? -1.0 : 1.0), py = *y - p->y;
    double c = cos(p->turn * DEGREES), s = sin(p->turn * DEGREES);
    *x = (float)((px * c + py * s) * p->scale);
    *y = (float)((py * c - px * s) * p->scale);
}

void figure_place(const struct figure *from, const struct figure_placing *placing, struct figure *to) {
    to->lines = from->lines, to->cut = from->cut;
    for (uint32_t i = 0; i < from->lines; i++) {
        to->line[i] = from->line[i];
        place_point(placing, &to->line[i].x1, &to->line[i].y1);
        place_point(placing, &to->line[i].x2, &to->line[i].y2);
    }
}

/* How far a point is from one line, its ends included. */
static double from_line(const struct figure_line *l, double x, double y) {
    double dx = (double)l->x2 - l->x1, dy = (double)l->y2 - l->y1, square = dx * dx + dy * dy;
    double t = square > 0.0 ? ((x - l->x1) * dx + (y - l->y1) * dy) / square : 0.0;
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    return hypot(x - (l->x1 + t * dx), y - (l->y1 + t * dy));
}

double figure_distance(const struct figure *f, double x, double y) {
    double nearest = FAR;
    for (uint32_t i = 0; i < f->lines; i++) {
        nearest = fmin(nearest, from_line(&f->line[i], x, y));
    }
    return nearest;
}

/* The gap between the points of a figure's ink that are looked at: about SAMPLES of them, never closer than one step. */
static double sampling_gap(const struct figure *f) {
    struct figure_size size;
    return figure_measure(f, &size) ? fmax(1.0, size.length / SAMPLES) : 1.0;
}

double figure_apart(const struct figure *a, const struct figure *b) {
    double gap = sampling_gap(a), farthest = 0.0;
    for (uint32_t i = 0; i < a->lines; i++) {
        const struct figure_line *l = &a->line[i];
        uint32_t pieces = (uint32_t)ceil(length_of(l) / gap);
        for (uint32_t k = 0; k <= pieces; k++) {
            double t = pieces > 0 ? (double)k / pieces : 0.0;
            farthest = fmax(farthest, figure_distance(b, l->x1 + t * (l->x2 - l->x1), l->y1 + t * (l->y2 - l->y1)));
        }
    }
    return farthest;
}

/* Whether the point touches any line of the figure but line `own`. */
static bool touches_another(const struct figure *f, uint32_t own, double x, double y, double reach) {
    for (uint32_t i = 0; i < f->lines; i++) {
        if (i != own && from_line(&f->line[i], x, y) <= reach) {
            return true;
        }
    }
    return false;
}

uint32_t figure_loose_ends(const struct figure *f, double reach) {
    uint32_t loose = 0;
    for (uint32_t i = 0; i < f->lines; i++) {
        loose += touches_another(f, i, f->line[i].x1, f->line[i].y1, reach) ? 0u : 1u;
        loose += touches_another(f, i, f->line[i].x2, f->line[i].y2, reach) ? 0u : 1u;
    }
    return loose;
}

/* The mean distance of the lines' middles from a point, each weighed by its length. */
static double mean_radius(const struct figure *f, const struct figure_size *size) {
    double sum = 0.0;
    for (uint32_t i = 0; i < f->lines; i++) {
        double mx = (f->line[i].x1 + f->line[i].x2) / 2.0, my = (f->line[i].y1 + f->line[i].y2) / 2.0;
        sum += length_of(&f->line[i]) * hypot(mx - size->x, my - size->y);
    }
    return sum / size->length;
}

/* One point of a line weighed against the circle: how far it strays, and which sector it lies in. */
static void weigh_point(struct figure_round *round, bool *sector, double x, double y) {
    double radius = hypot(x - round->x, y - round->y);
    double angle = atan2(y - round->y, x - round->x) / DEGREES + 180.0;
    uint32_t which = (uint32_t)(angle / (360.0 / FIGURE_SECTORS)) % FIGURE_SECTORS;
    round->unevenness = fmax(round->unevenness, fabs(radius - round->radius) / round->radius);
    round->covered += sector[which] ? 0u : 1u;
    sector[which] = true;
}

bool figure_roundness(const struct figure *f, struct figure_round *round) {
    bool sector[FIGURE_SECTORS] = {false};
    struct figure_size size;
    *round = (struct figure_round){0};
    if (!figure_measure(f, &size)) {
        return false;
    }
    round->x = size.x, round->y = size.y;
    round->radius = mean_radius(f, &size);
    if (round->radius <= 0.0) {
        return false;
    }
    for (uint32_t i = 0; i < f->lines; i++) {
        const struct figure_line *l = &f->line[i];
        uint32_t pieces = (uint32_t)fmin(64.0, ceil(length_of(l) / (round->radius * 0.1))) + 1u;
        for (uint32_t k = 0; k <= pieces; k++) {
            double share = (double)k / pieces;
            weigh_point(round, sector, l->x1 + share * (l->x2 - l->x1), l->y1 + share * (l->y2 - l->y1));
        }
    }
    return true;
}
