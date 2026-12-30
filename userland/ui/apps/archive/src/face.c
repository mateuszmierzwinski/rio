#define _GNU_SOURCE
#include "face.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "effects.h"
#include "fmt.h"
#include "layout.h"
#include "look.h"
#include "ui.h"

#define TEXT_MAX 512

void face_text(const struct face *f, int32_t x, int32_t y, int32_t width, const char *text, canvas_color colour) {
    char cut[TEXT_MAX + 8];
    size_t keep = strlen(text) < TEXT_MAX ? strlen(text) : TEXT_MAX;
    snprintf(cut, TEXT_MAX + 1, "%s", text);
    while (keep > 0 && canvas_text_width(f->font, FACE_PX, cut) > width) {
        keep = keep > 4 ? keep - 4 : 0;
        snprintf(cut, TEXT_MAX + 1, "%s", text);
        fmt_cut(cut, keep);
    }
    if (keep > 0 && width > 0) {
        (void)canvas_text(f->canvas, f->font, x, y, FACE_PX, cut, colour);
    }
}

void face_text_right(const struct face *f, int32_t x, int32_t y, int32_t width, const char *text, canvas_color colour) {
    int32_t wide = canvas_text_width(f->font, FACE_PX, text);
    face_text(f, wide < width ? x + width - wide : x, y, width, text, colour);
}

void face_button(const struct face *f, struct canvas_rect at, const char *label, bool live) {
    int32_t wide = canvas_text_width(f->font, FACE_PX, label);
    canvas_round_rect(f->canvas, at, 7, look_field(live ? 200 : 70));
    (void)canvas_text(f->canvas, f->font, at.x + (at.w - wide) / 2, at.y + at.h / 2 + 5, FACE_PX, label, live ? look_ink() : look_grey());
}

/* The sheet's buttons for the flow as it stands, the rightmost first; how many. */
static int32_t sheet_buttons(const struct flow *flow, bool small, const char *label[2]) {
    if (flow->stage == FLOW_ASKING) {
        label[0] = "Do not extract", label[1] = "Extract anyway";
        return 2;
    }
    label[0] = flow_busy(flow) ? "Cancel" : (small ? "Close" : "OK");
    return 1;
}

/* The line that says a tool runs, with one to three dots after it that change as time passes: it is alive. */
static void draw_the_progress(const struct face *f, struct canvas_rect sheet, const struct flow *flow) {
    static const char *const dots[] = {" \u00b7", " \u00b7 \u00b7", " \u00b7 \u00b7 \u00b7"};
    char line[FLOW_LINE + 16], words[FLOW_LINE];
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    flow_progress(flow, words, sizeof words);
    snprintf(line, sizeof line, "%s%s", words, dots[(now.tv_sec * 2 + now.tv_nsec / 500000000L) % 3]);
    face_text(f, sheet.x + 20, sheet.y + 34, sheet.w - 40, line, look_ink());
}

void face_sheet(const struct face *f, struct canvas_rect sheet, const struct flow *flow, bool small) {
    const char *label[2];
    int32_t buttons = sheet_buttons(flow, small, label);
    if (!small) {
        canvas_fill(f->canvas, sheet, UI_PAPER);
        canvas_round_rect(f->canvas, sheet, 10, look_field(110));
    }
    if (flow_busy(flow)) {
        draw_the_progress(f, sheet, flow);
    }
    for (uint32_t i = 0; !flow_busy(flow) && i < flow->lines; i++) {
        face_text(f, sheet.x + 20, sheet.y + 34 + (int32_t)i * LAYOUT_LINE, sheet.w - 40, flow->said[i], look_ink());
    }
    for (int32_t i = 0; i < buttons; i++) {
        face_button(f, layout_sheet_button(sheet, i), label[i], true);
    }
}

bool face_sheet_press(struct flow *flow, struct canvas_rect sheet, int32_t x, int32_t y) {
    bool asking = flow->stage == FLOW_ASKING;
    int32_t hit = layout_sheet_button_at(sheet, asking ? 2 : 1, x, y);
    if (hit < 0) {
        return false;
    }
    if (asking) {
        flow_answer(flow, hit == 1);
        return false;
    }
    if (flow_busy(flow)) {
        flow_cancel(flow);
        return false;
    }
    return true;
}
