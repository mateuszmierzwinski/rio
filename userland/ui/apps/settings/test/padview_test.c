#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "padview.h"

static const struct padview_part *part_for(uint16_t button) {
    uint32_t n;
    const struct padview_part *p = padview_parts(&n);
    for (uint32_t i = 0; i < n; i++) {
        if (p[i].kind == PADVIEW_BUTTON && p[i].button == button) {
            return &p[i];
        }
    }
    return NULL;
}

static const struct padview_part *kind_of(enum padview_kind kind, bool right) {
    uint32_t n;
    const struct padview_part *p = padview_parts(&n);
    for (uint32_t i = 0; i < n; i++) {
        if (p[i].kind == kind && p[i].right == right) {
            return &p[i];
        }
    }
    return NULL;
}

static void test_every_button_has_a_part_inside_the_picture(void) {
    const uint16_t all[] = {PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_START, PAD_BACK, PAD_LEFT_BUMPER,
                            PAD_RIGHT_BUMPER, PAD_HOME, PAD_A, PAD_B, PAD_X, PAD_Y};
    uint32_t n;
    const struct padview_part *p = padview_parts(&n);
    for (uint32_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        assert(part_for(all[i]) != NULL);
    }
    for (uint32_t i = 0; i < n; i++) {
        assert(p[i].x >= 0 && p[i].y >= 0 && p[i].w > 0 && p[i].h > 0);
        assert(p[i].x + p[i].w <= PADVIEW_W && p[i].y + p[i].h <= PADVIEW_H);
    }
    assert(strcmp(part_for(PAD_A)->label, "A") == 0 && part_for(PAD_A)->y > part_for(PAD_Y)->y);
    assert(part_for(PAD_X)->x < part_for(PAD_B)->x);
}

static void test_only_what_is_held_glows(void) {
    struct pad_state s = {.buttons = PAD_A | PAD_LEFT_STICK, .right_trigger = 1};
    assert(padview_lit(part_for(PAD_A), &s) && !padview_lit(part_for(PAD_B), &s));
    assert(padview_lit(kind_of(PADVIEW_STICK, false), &s) && !padview_lit(kind_of(PADVIEW_STICK, true), &s));
    assert(padview_lit(kind_of(PADVIEW_TRIGGER, true), &s) && !padview_lit(kind_of(PADVIEW_TRIGGER, false), &s));
}

static void test_a_trigger_fills_as_it_is_pulled(void) {
    struct pad_state s = {.left_trigger = 255, .right_trigger = 128};
    assert(padview_pull(kind_of(PADVIEW_TRIGGER, false), &s) == 100);
    assert(padview_pull(kind_of(PADVIEW_TRIGGER, true), &s) == 50);
    assert(padview_pull(part_for(PAD_A), &s) == 0);
}

static void test_a_knob_follows_its_stick(void) {
    struct pad_state s = {.left_x = -32768, .left_y = 32767, .right_x = 16384};
    int32_t dx, dy;
    padview_knob(kind_of(PADVIEW_STICK, false), &s, 12, &dx, &dy);
    assert(dx == -12 && dy == -11); /* left, and up on the pad is up on the screen */
    padview_knob(kind_of(PADVIEW_STICK, true), &s, 12, &dx, &dy);
    assert(dx == 6 && dy == 0);
    padview_knob(part_for(PAD_A), &s, 12, &dx, &dy);
    assert(dx == 0 && dy == 0);
}

int main(void) {
    test_every_button_has_a_part_inside_the_picture();
    test_only_what_is_held_glows();
    test_a_trigger_fills_as_it_is_pulled();
    test_a_knob_follows_its_stick();
    puts("padview: ok");
    return 0;
}
