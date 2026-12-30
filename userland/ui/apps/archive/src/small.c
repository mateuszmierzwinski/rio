#define _GNU_SOURCE
#include "small.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "face.h"
#include "keys.h"
#include "layout.h"

#define WORK_MS 30
#define IDLE_MS 500
#define PLAIN_LINES 2u /* an end with no more words than these, and well, needs no reading */

static struct {
    struct ui *ui;
    struct ui_window win;
    const struct canvas_font *font;
    struct layout l;
    struct flow *flow;
    const struct small_job *job;
    struct archive archive;
    bool opening;    /* the archive is being listed; the extraction comes after */
    uint32_t buttons;
    char progress[FLOW_LINE];
    long tick;
    bool stale;
    bool closing;
} s;

/* The job's first tool started. */
static void begin(void) {
    const struct small_job *job = s.job;
    archive_init(&s.archive);
    if (job->extract != NULL) {
        s.opening = flow_open(s.flow, &s.archive, job->extract);
    } else {
        (void)flow_pack(s.flow, job->out, job->folder, job->names, job->count);
    }
}

/* The work moved on. An archive that was listed is then extracted beside
 * itself. True while there is more to wait for: a tool running. */
static bool step(int timeout_ms) {
    if (flow_poll(s.flow, timeout_ms)) {
        return true;
    }
    if (s.opening && s.flow->stage == FLOW_ENDED) {
        s.opening = false;
        if (s.flow->end == FLOW_WELL) {
            (void)flow_extract_here(s.flow, &s.archive);
        }
    }
    return flow_busy(s.flow);
}

/* ── without a desktop ─────────────────────────────────────────────────── */

/* The whole job with no window: a question is answered with no, and the last words go to the terminal. */
static int run_on_the_terminal(void) {
    begin();
    while (step(200)) {
    }
    if (s.flow->stage == FLOW_ASKING) {
        for (uint32_t i = 0; i < s.flow->lines; i++) {
            fprintf(stderr, "rio-archive: %s\n", s.flow->said[i]);
        }
        flow_answer(s.flow, false);
    }
    for (uint32_t i = 0; i < s.flow->lines; i++) {
        fprintf(stderr, "rio-archive: %s\n", s.flow->said[i]);
    }
    return (int)s.flow->end;
}

/* ── the window ────────────────────────────────────────────────────────── */

static void draw(void) {
    const struct face f = {&s.win.canvas, s.font};
    struct canvas_rect body = {0, UI_CONTENT_TOP, s.l.w, s.l.h - UI_CONTENT_TOP};
    do {
        ui_draw_begin(s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        face_sheet(&f, layout_sheet(&s.l, true), s.flow, true);
    } while (!ui_draw_end(s.ui, &s.win));
    ui_damage(s.ui, &s.win, body);
    flow_progress(s.flow, s.progress, sizeof s.progress);
    s.stale = false;
}

/* Whether the work has ended with nothing the person needs to read: the window may close by itself. */
static bool ended_plainly(void) {
    return s.flow->stage == FLOW_ENDED && s.flow->end == FLOW_WELL && s.flow->lines <= PLAIN_LINES;
}

static void on_event(const struct window_event *ev) {
    uint32_t fresh = ev->kind == EV_POINTER ? ev->buttons & ~s.buttons : 0;
    if (ev->kind == EV_POINTER) {
        s.buttons = ev->buttons;
    }
    if ((fresh & BUTTON_LEFT) != 0 && face_sheet_press(s.flow, layout_sheet(&s.l, true), ev->x, ev->y)) {
        s.closing = true;
    } else if (ev->kind == EV_KEY && ev->down != 0 && ev->keysym == KEY_ESCAPE) {
        s.closing = s.flow->stage == FLOW_ENDED;
        flow_cancel(s.flow);
    }
    s.stale = s.stale || ev->kind == EV_LOOK || fresh != 0 || ev->kind == EV_KEY;
}

/* The tool is given up to `timeout_ms`; the window is drawn again when what it says changed. */
static void work(int timeout_ms) {
    char progress[FLOW_LINE];
    struct timespec t;
    bool running = step(timeout_ms);
    clock_gettime(CLOCK_MONOTONIC, &t);
    flow_progress(s.flow, progress, sizeof progress);
    s.stale = s.stale || !running || strcmp(progress, s.progress) != 0 || s.tick != t.tv_sec * 2 + t.tv_nsec / 500000000L;
    s.tick = t.tv_sec * 2 + t.tv_nsec / 500000000L;
}

/* Until the window is closed, or the work ended with nothing to read. Closing it while a tool runs cancels the tool. */
static void run(void) {
    struct window_event ev;
    while (!s.closing && !ended_plainly()) {
        bool busy = flow_busy(s.flow) || s.opening;
        int got = ui_next_event(s.ui, &ev, busy || s.stale ? 0 : IDLE_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (busy) {
            work(got == 1 ? 0 : WORK_MS); /* the tool is read even while events keep coming */
        }
        if (got == 0 && s.stale) {
            draw();
        }
    }
}

/* How the job ended, for the program's exit code: a tool still running, or a question open, was given up. */
static int ended_as(void) {
    if (s.flow->stage != FLOW_ENDED) {
        flow_cancel(s.flow);
        return FLOW_CANCELLED;
    }
    return (int)s.flow->end;
}

int small_run(const struct small_start *start) {
    int ended;
    memset(&s, 0, sizeof s);
    s.ui = start->ui, s.font = start->font, s.flow = start->flow, s.job = start->job;
    s.l = (struct layout){LAYOUT_SMALL_W, LAYOUT_SMALL_H};
    if (s.ui == NULL) {
        ended = run_on_the_terminal();
    } else if (ui_window_open(s.ui, &s.win, s.l.w, s.l.h, s.job->extract != NULL ? "Extracting" : "Compressing") != 0) {
        return FLOW_FAILED;
    } else {
        begin();
        draw();
        run();
        ended = ended_as();
        ui_window_close(s.ui, &s.win);
    }
    flow_free(s.flow);
    archive_free(&s.archive);
    return ended;
}
