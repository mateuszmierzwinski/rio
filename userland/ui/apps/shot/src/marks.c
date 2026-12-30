#include "marks.h"

#include <stdlib.h>
#include <string.h>

#define FIRST_ROOM 64u /* a stroke's points at first; doubled as it grows */

static int32_t tame(int64_t v) {
    return (int32_t)(v < -MARK_REACH ? -MARK_REACH : v > MARK_REACH ? MARK_REACH : v);
}

static struct geom_point tamed(struct geom_point p) {
    return (struct geom_point){tame(p.x), tame(p.y)};
}

static bool is_stroke(const struct mark *k) {
    return k->kind == MARK_PEN || k->kind == MARK_HIGHLIGHT;
}

void marks_init(struct marks *m) {
    memset(m, 0, sizeof *m);
}

void marks_free(struct marks *m) {
    for (uint32_t i = 0; i < MARKS_MAX; i++) {
        free(m->mark[i].point);
    }
    marks_init(m);
}

/* A point put after a stroke's others, its room doubled when full. False at MARK_POINTS_MAX, or with no memory. */
static bool add_point(struct mark *k, struct geom_point p) {
    if (k->points >= MARK_POINTS_MAX) {
        return false;
    }
    if (k->points == k->room) {
        uint32_t room = k->room == 0 ? FIRST_ROOM : k->room * 2u;
        struct geom_point *grown = realloc(k->point, (size_t)room * sizeof *grown);
        if (grown == NULL) {
            return false;
        }
        k->point = grown, k->room = room;
    }
    k->point[k->points++] = p;
    return true;
}

bool marks_begin(struct marks *m, enum mark_kind kind, canvas_color colour, int32_t size, struct geom_point at) {
    struct mark *k = &m->mark[m->count < MARKS_MAX ? m->count : 0];
    if (m->open || m->count >= MARKS_MAX) {
        return false;
    }
    free(k->point); /* of a mark that was taken back and is now forgotten */
    *k = (struct mark){.kind = kind, .colour = colour, .size = size, .a = tamed(at), .b = tamed(at)};
    if (kind == MARK_LABEL) {
        k->b = (struct geom_point){0, 0};
    }
    if (is_stroke(k) && !add_point(k, k->a)) {
        return false;
    }
    m->open = true, m->steps = m->done;
    return true;
}

bool marks_extend(struct marks *m, struct geom_point at) {
    struct mark *k = &m->mark[m->open ? m->count : 0];
    struct geom_point p = tamed(at);
    if (!m->open || k->kind == MARK_LABEL) {
        return false;
    }
    if (is_stroke(k)) {
        struct geom_point last = k->point[k->points - 1u];
        return (last.x != p.x || last.y != p.y) && add_point(k, p);
    }
    if (k->b.x == p.x && k->b.y == p.y) {
        return false;
    }
    k->b = p;
    return true;
}

static struct mark *open_label(struct marks *m) {
    return m->open && m->mark[m->count].kind == MARK_LABEL ? &m->mark[m->count] : NULL;
}

bool marks_type(struct marks *m, const char *utf8) {
    struct mark *k = open_label(m);
    size_t had = k != NULL ? strlen(k->text) : 0, more = utf8 != NULL ? strlen(utf8) : 0;
    if (k == NULL || more == 0 || had + more >= MARK_TEXT_MAX) {
        return false;
    }
    memcpy(k->text + had, utf8, more + 1u);
    return true;
}

bool marks_untype(struct marks *m) {
    struct mark *k = open_label(m);
    size_t n = k != NULL ? strlen(k->text) : 0;
    if (n == 0) {
        return false;
    }
    do {
        n--;
    } while (n > 0 && ((unsigned char)k->text[n] & 0xc0u) == 0x80u); /* a character's later bytes go with its first */
    k->text[n] = '\0';
    return true;
}

void marks_measure(struct marks *m, int32_t width, int32_t height) {
    struct mark *k = open_label(m);
    if (k != NULL) {
        k->b = (struct geom_point){tame(width), tame(height)};
    }
}

const struct mark *marks_open(const struct marks *m) {
    return m->open ? &m->mark[m->count] : NULL;
}

/* Whether there is anything to a mark: words, a line with two ends, a stroke's point. */
static bool is_something(const struct mark *k) {
    if (k->kind == MARK_LABEL) {
        return k->text[0] != '\0';
    }
    return is_stroke(k) ? k->points > 0 : k->a.x != k->b.x || k->a.y != k->b.y;
}

/* A step put after those done, the oldest forgotten when there is no room; those taken back are forgotten. */
static void record(struct marks *m, struct mark_step step) {
    if (m->done == MARKS_STEPS_MAX) {
        memmove(&m->step[0], &m->step[1], (MARKS_STEPS_MAX - 1u) * sizeof m->step[0]);
        m->done--;
    }
    m->step[m->done++] = step;
    m->steps = m->done;
    m->changes++;
}

bool marks_finish(struct marks *m) {
    if (!m->open) {
        return false;
    }
    m->open = false;
    if (!is_something(&m->mark[m->count])) {
        return false;
    }
    record(m, (struct mark_step){MARK_STEP_ADD, (int32_t)m->count, 0, 0});
    m->count++;
    return true;
}

void marks_abandon(struct marks *m) {
    m->open = false;
}

/* Mark `index` when it is on the list and shows, or NULL. */
static struct mark *shown(struct marks *m, int32_t index) {
    return index >= 0 && (uint32_t)index < m->count && !m->mark[index].erased ? &m->mark[index] : NULL;
}

bool marks_erase(struct marks *m, int32_t index) {
    struct mark *k = shown(m, index);
    if (k == NULL) {
        return false;
    }
    k->erased = true;
    record(m, (struct mark_step){MARK_STEP_ERASE, index, 0, 0});
    return true;
}

/* A mark moved by (dx, dy): its ends and its points (a label's b is its size, and stays). */
static void shift(struct mark *k, int32_t dx, int32_t dy) {
    k->a = (struct geom_point){tame((int64_t)k->a.x + dx), tame((int64_t)k->a.y + dy)};
    if (k->kind != MARK_LABEL) {
        k->b = (struct geom_point){tame((int64_t)k->b.x + dx), tame((int64_t)k->b.y + dy)};
    }
    for (uint32_t i = 0; i < k->points; i++) {
        k->point[i] = (struct geom_point){tame((int64_t)k->point[i].x + dx), tame((int64_t)k->point[i].y + dy)};
    }
}

bool marks_drag(struct marks *m, int32_t index, int32_t dx, int32_t dy) {
    struct mark *k = shown(m, index);
    if (k == NULL) {
        return false;
    }
    shift(k, tame(dx), tame(dy));
    m->changes++;
    return true;
}

bool marks_drop(struct marks *m, int32_t index, int32_t dx, int32_t dy) {
    if (shown(m, index) == NULL || (dx == 0 && dy == 0)) {
        return false;
    }
    record(m, (struct mark_step){MARK_STEP_MOVE, index, tame(dx), tame(dy)});
    return true;
}

/* A step's effect on its mark, forwards or backwards. */
static void apply(struct marks *m, const struct mark_step *step, bool forwards) {
    struct mark *k = &m->mark[step->index];
    if (step->kind == MARK_STEP_ADD) {
        m->count = forwards ? m->count + 1u : m->count - 1u;
    } else if (step->kind == MARK_STEP_ERASE) {
        k->erased = forwards;
    } else {
        shift(k, forwards ? step->dx : -step->dx, forwards ? step->dy : -step->dy);
    }
    m->changes++;
}

bool marks_can_undo(const struct marks *m) {
    return !m->open && m->done > 0;
}

bool marks_can_redo(const struct marks *m) {
    return !m->open && m->done < m->steps;
}

bool marks_undo(struct marks *m) {
    if (!marks_can_undo(m)) {
        return false;
    }
    apply(m, &m->step[--m->done], false);
    return true;
}

bool marks_redo(struct marks *m) {
    if (!marks_can_redo(m)) {
        return false;
    }
    apply(m, &m->step[m->done++], true);
    return true;
}

/* Whether p is within `reach` of the line from a to b (of the point a, when they are one). */
static bool near_line(struct geom_point p, struct geom_point a, struct geom_point b, int32_t reach) {
    double dx = (double)b.x - a.x, dy = (double)b.y - a.y, px = (double)p.x - a.x, py = (double)p.y - a.y;
    double length = dx * dx + dy * dy, t = length > 0.0 ? (px * dx + py * dy) / length : 0.0;
    double nx, ny;
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    nx = px - t * dx, ny = py - t * dy;
    return nx * nx + ny * ny <= (double)reach * reach;
}

static bool near_stroke(const struct mark *k, struct geom_point p, int32_t reach) {
    for (uint32_t i = 0; i < k->points; i++) {
        if (near_line(p, k->point[i], k->point[i + 1u < k->points ? i + 1u : i], reach)) {
            return true;
        }
    }
    return false;
}

static bool near_box(const struct mark *k, struct geom_point p, int32_t reach) {
    struct geom_point c = {k->b.x, k->a.y}, d = {k->a.x, k->b.y};
    return near_line(p, k->a, c, reach) || near_line(p, c, k->b, reach) || near_line(p, k->b, d, reach) ||
           near_line(p, d, k->a, reach);
}

static bool in_label(const struct mark *k, struct geom_point p, int32_t slack) {
    return geom_inside((struct canvas_rect){k->a.x - slack, k->a.y - slack, k->b.x + 2 * slack, k->b.y + 2 * slack}, p.x, p.y);
}

static bool touches(const struct mark *k, struct geom_point p, int32_t slack) {
    int32_t reach = k->size / 2 + slack;
    switch (k->kind) {
    case MARK_LABEL:
        return in_label(k, p, slack);
    case MARK_BOX:
        return near_box(k, p, reach);
    case MARK_ARROW:
        return near_line(p, k->a, k->b, reach);
    default:
        return near_stroke(k, p, reach);
    }
}

int32_t marks_hit(const struct marks *m, struct geom_point at, int32_t slack) {
    int32_t give = slack < 0 ? 0 : tame(slack);
    for (int32_t i = (int32_t)m->count - 1; i >= 0; i--) {
        if (!m->mark[i].erased && touches(&m->mark[i], tamed(at), give)) {
            return i;
        }
    }
    return MARK_NONE;
}

int32_t marks_label_at(const struct marks *m, struct geom_point at) {
    for (int32_t i = (int32_t)m->count - 1; i >= 0; i--) {
        const struct mark *k = &m->mark[i];
        if (!k->erased && k->kind == MARK_LABEL && in_label(k, tamed(at), 0)) {
            return i;
        }
    }
    return MARK_NONE;
}
