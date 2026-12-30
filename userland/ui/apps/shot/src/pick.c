#include "pick.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "full.h"
#include "geom.h"
#include "picker.h"

#define TOP UI_CONTENT_TOP /* the tab's rows, above the screen's top when the window has the whole screen */
#define DIM 110            /* of 255: how much black lies over what is not marked */
#define TAG_PX 13.0f
#define TAG_H 22
#define HINT_W 470
#define IDLE_MS 1000
#define LINE 0xffffffffu

static struct {
    const struct pick_job *job;
    struct ui_window win;
    struct canvas dim;         /* the frozen picture, dimmed */
    struct picker picker;
    struct canvas_rect marked; /* what the window shows marked */
    struct canvas_rect dirty;  /* the part of the screen that is not plain dim */
    bool shows_by_window;      /* which way of marking the hint names */
} p;

static struct canvas_rect whole_screen(void) {
    return (struct canvas_rect){0, 0, p.job->frozen->width, p.job->frozen->height};
}

/* The frozen picture once more, with black over it. False with no memory. */
static bool make_the_dim(void) {
    const struct canvas *frozen = p.job->frozen;
    size_t bytes = (size_t)frozen->width * (size_t)frozen->height * 4u;
    p.dim = (struct canvas){malloc(bytes), frozen->width, frozen->height, frozen->width};
    if (p.dim.px == NULL) {
        return false;
    }
    canvas_copy(&p.dim, 0, 0, frozen, whole_screen());
    canvas_fill_over(&p.dim, whole_screen(), canvas_rgba(0, 0, 0, DIM));
    return true;
}

/* Words on a dark plate, at a place of the screen. */
static void plate(struct canvas_rect at, const char *words) {
    struct canvas *c = &p.win.canvas;
    canvas_round_rect(c, (struct canvas_rect){at.x, at.y + TOP, at.w, at.h}, 6, canvas_rgba(0, 0, 0, 190));
    if (p.job->font != NULL) {
        (void)canvas_text(c, p.job->font, at.x + (at.w - canvas_text_width(p.job->font, TAG_PX, words)) / 2, at.y + TOP + 15, TAG_PX,
                          words, LINE);
    }
}

static struct canvas_rect hint_box(void) {
    return (struct canvas_rect){(p.job->frozen->width - HINT_W) / 2, 10, HINT_W, TAG_H};
}

/* Where a region's size is written: under its left end, or inside its foot when the screen ends there. */
static struct canvas_rect tag_box(struct canvas_rect marked) {
    int32_t y = marked.y + marked.h + 6;
    if (y + TAG_H > p.job->frozen->height) {
        y = marked.y + marked.h - TAG_H - 6;
    }
    return (struct canvas_rect){marked.x, y, 110, TAG_H};
}

/* The marked part undimmed, a thin line around it, and a region's size beside it. */
static void draw_the_marked(struct canvas_rect m) {
    struct canvas *c = &p.win.canvas;
    char size[32];
    canvas_copy(c, m.x, m.y + TOP, p.job->frozen, m);
    canvas_fill(c, (struct canvas_rect){m.x, m.y + TOP, m.w, 1}, LINE);
    canvas_fill(c, (struct canvas_rect){m.x, m.y + TOP + m.h - 1, m.w, 1}, LINE);
    canvas_fill(c, (struct canvas_rect){m.x, m.y + TOP, 1, m.h}, LINE);
    canvas_fill(c, (struct canvas_rect){m.x + m.w - 1, m.y + TOP, 1, m.h}, LINE);
    if (!p.picker.by_window) {
        snprintf(size, sizeof size, "%d \u00d7 %d", (int)m.w, (int)m.h);
        plate(tag_box(m), size);
    }
}

/* What changed on the screen drawn again: the dim put back where the last marking stood, then this one. */
static void draw(void) {
    struct canvas_rect m = picker_marked(&p.picker), now = geom_union(hint_box(), m.w > 0 ? geom_union(m, tag_box(m)) : m);
    struct canvas_rect changed = geom_union(p.dirty, now);
    canvas_copy(&p.win.canvas, changed.x, changed.y + TOP, &p.dim, changed);
    if (m.w > 0) {
        draw_the_marked(m);
    }
    plate(hint_box(), p.picker.by_window ? "Click a window  \u00b7  Space: mark a region  \u00b7  Esc: cancel"
                                         : "Drag to mark a region  \u00b7  Space: pick a window  \u00b7  Esc: cancel");
    ui_damage(p.job->ui, &p.win, (struct canvas_rect){changed.x, changed.y + TOP, changed.w, changed.h});
    p.marked = m, p.dirty = now, p.shows_by_window = p.picker.by_window;
}

/* Everything drawn: after the window opened, and after it was given another size. */
static void draw_everything(void) {
    p.dirty = whole_screen();
    draw();
}

/* The window as large as the screen and the tab's rows, drawn, then given the whole screen. */
static bool open_the_window(void) {
    const struct canvas *frozen = p.job->frozen;
    if (ui_window_open(p.job->ui, &p.win, frozen->width, frozen->height + TOP, "Screenshot") != 0) {
        return false;
    }
    draw_everything();
    ui_window_resizable(p.job->ui, &p.win);
    (void)full_request(p.job->ui, &p.win, true);
    return true;
}

/* The desktop asks for a size: the window takes it when it is not the one it has. */
static void on_configure(const struct window_event *ev) {
    if ((ev->x != p.win.canvas.width || ev->y != p.win.canvas.height) &&
        ui_window_resize(p.job->ui, &p.win, ev->x, ev->y) == 0) {
        draw_everything();
    }
}

static enum picker_outcome on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        return picker_pointer(&p.picker, ev->x, ev->y - TOP, (ev->buttons & 1u) != 0);
    }
    if (ev->kind == EV_KEY && ev->down != 0) {
        return picker_key(&p.picker, ev->keysym);
    }
    if (ev->kind == EV_CONFIGURE) {
        on_configure(ev);
    }
    return ev->kind == EV_CLOSE ? PICKER_CANCELLED : PICKER_SAME;
}

/* The window drawn again when what is marked, or the way of marking, is not what it shows. */
static void draw_what_changed(void) {
    struct canvas_rect m = picker_marked(&p.picker);
    if (memcmp(&m, &p.marked, sizeof m) != 0 || p.picker.by_window != p.shows_by_window) {
        draw();
    }
}

/* Events until something is taken or given up. They are taken while they
 * come and the window is drawn when none waits: a drag is many of them. */
static enum pick_result run(void) {
    struct window_event ev;
    enum picker_outcome outcome = PICKER_SAME;
    bool stale = false;
    while (outcome != PICKER_TAKEN && outcome != PICKER_CANCELLED) {
        int got = ui_next_event(p.job->ui, &ev, stale ? 0 : IDLE_MS);
        if (got < 0) {
            return PICK_FAILED;
        }
        if (got == 1) {
            outcome = on_event(&ev);
            stale = stale || outcome == PICKER_CHANGED;
        } else if (stale) {
            draw_what_changed();
            stale = false;
        }
    }
    return outcome == PICKER_TAKEN ? PICK_TAKEN : PICK_CANCELLED;
}

enum pick_result pick_run(const struct pick_job *job, struct canvas_rect *taken) {
    enum pick_result result = PICK_FAILED;
    memset(&p, 0, sizeof p);
    p.job = job;
    picker_init(&p.picker, job->by_window, job->window, job->windows, job->frozen->width, job->frozen->height);
    if (make_the_dim() && open_the_window()) {
        result = run();
        (void)full_request(job->ui, &p.win, false);
        ui_window_close(job->ui, &p.win);
    }
    if (result == PICK_TAKEN) {
        *taken = picker_marked(&p.picker);
    }
    free(p.dim.px);
    return result;
}
