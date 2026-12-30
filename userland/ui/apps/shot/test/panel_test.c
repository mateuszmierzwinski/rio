/* panel: every control inside the window, none over another, found where it stands; the delay choices. */
#include "panel.h"

#include <string.h>

#include "check.h"

static bool overlap(struct canvas_rect a, struct canvas_rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* Whether control (g, i) is in the window, clear of the sheet and of every control before it. */
static bool stands_alone(uint32_t g, uint32_t i) {
    struct canvas_rect box = panel_box((enum panel_group)g, i);
    bool ok = box.w > 0 && box.x >= 0 && box.y >= PANEL_TOP && box.x + box.w <= PANEL_W && !overlap(box, panel_sheet());
    for (uint32_t h = 0; h <= g; h++) {
        for (uint32_t j = 0; j < (h == g ? i : panel_count((enum panel_group)h)); j++) {
            ok = ok && !overlap(box, panel_box((enum panel_group)h, j));
        }
    }
    return ok;
}

static void test_every_control_stands_alone_and_is_found(void) {
    uint32_t controls = 0;
    for (uint32_t g = 0; g < PANEL_GROUPS; g++) {
        for (uint32_t i = 0; i < panel_count((enum panel_group)g); i++, controls++) {
            struct canvas_rect box = panel_box((enum panel_group)g, i);
            struct panel_control hit = {PANEL_GROUPS, 99};
            CHECK(stands_alone(g, i));
            CHECK(panel_at(box.x + box.w / 2, box.y + box.h / 2, &hit) && (uint32_t)hit.group == g && hit.index == i);
        }
    }
    CHECK(controls == 3 + 4 + 1 + 4 + 6 + 6 + 3 + 2);
}

static void test_no_control_where_there_is_none(void) {
    struct panel_control hit = {PANEL_GROUPS, 99};
    struct canvas_rect sheet = panel_sheet();
    CHECK(!panel_at(sheet.x + 5, sheet.y + 5, &hit) && !panel_at(-1, -1, &hit) && !panel_at(PANEL_W + 5, 60, &hit));
    CHECK(hit.group == PANEL_GROUPS && hit.index == 99);
    CHECK(panel_box(PANEL_MODE, 3).w == 0 && panel_box(PANEL_GROUPS, 0).w == 0 && panel_count(PANEL_GROUPS) == 0);
}

static void test_labels(void) {
    CHECK(strcmp(panel_label(PANEL_MODE, 0), "Whole screen") == 0 && strcmp(panel_label(PANEL_FILE, PANEL_DISCARD), "Discard") == 0);
    CHECK(strcmp(panel_label(PANEL_TOOL, 5), "Eraser") == 0 && strcmp(panel_label(PANEL_HISTORY, PANEL_REDO), "Redo") == 0);
    CHECK(panel_label(PANEL_COLOUR, 0) == NULL && panel_label(PANEL_TOOL, 6) == NULL && panel_label(PANEL_GROUPS, 0) == NULL);
}

static void test_delays(void) {
    CHECK(panel_delay_seconds(0) == 0 && panel_delay_seconds(1) == 3 && panel_delay_seconds(2) == 5 && panel_delay_seconds(3) == 10);
    CHECK(panel_delay_seconds(4) == 0);
    CHECK(panel_delay_choice(10) == 3 && panel_delay_choice(3) == 1 && panel_delay_choice(0) == 0);
    CHECK(panel_delay_choice(7) == 0 && panel_delay_choice(-1) == 0); /* no such choice: none */
}

static void test_the_sheet_and_the_line(void) {
    struct canvas_rect sheet = panel_sheet(), status = panel_status();
    CHECK(sheet.w > 600 && sheet.h > 300 && sheet.x + sheet.w <= PANEL_W);
    CHECK(status.y >= sheet.y + sheet.h && status.y + status.h <= PANEL_H && !overlap(sheet, status));
}

int main(void) {
    RUN(test_every_control_stands_alone_and_is_found);
    RUN(test_no_control_where_there_is_none);
    RUN(test_labels);
    RUN(test_delays);
    RUN(test_the_sheet_and_the_line);
    return check_failures != 0;
}
