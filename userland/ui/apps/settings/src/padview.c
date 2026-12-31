#include "padview.h"

#include <stddef.h>

#define ROUND(cx, cy, r) (int16_t)((cx) - (r)), (int16_t)((cy) - (r)), (int16_t)(2 * (r)), (int16_t)(2 * (r))

static const struct padview_part parts[] = {
    {PADVIEW_TRIGGER, 48, 0, 84, 16, 0, false, "LT"},
    {PADVIEW_TRIGGER, 288, 0, 84, 16, 0, true, "RT"},
    {PADVIEW_BUTTON, 40, 22, 100, 18, PAD_LEFT_BUMPER, false, "LB"},
    {PADVIEW_BUTTON, 280, 22, 100, 18, PAD_RIGHT_BUMPER, false, "RB"},
    {PADVIEW_STICK, ROUND(105, 106, 27), PAD_LEFT_STICK, false, NULL},
    {PADVIEW_STICK, ROUND(262, 172, 27), PAD_RIGHT_STICK, true, NULL},
    {PADVIEW_BUTTON, 146, 142, 20, 20, PAD_UP, false, NULL},
    {PADVIEW_BUTTON, 146, 182, 20, 20, PAD_DOWN, false, NULL},
    {PADVIEW_BUTTON, 126, 162, 20, 20, PAD_LEFT, false, NULL},
    {PADVIEW_BUTTON, 166, 162, 20, 20, PAD_RIGHT, false, NULL},
    {PADVIEW_BUTTON, 162, 98, 26, 14, PAD_BACK, false, NULL},
    {PADVIEW_BUTTON, ROUND(210, 105, 15), PAD_HOME, false, NULL},
    {PADVIEW_BUTTON, 232, 98, 26, 14, PAD_START, false, NULL},
    {PADVIEW_BUTTON, ROUND(318, 134, 14), PAD_A, false, "A"},
    {PADVIEW_BUTTON, ROUND(346, 106, 14), PAD_B, false, "B"},
    {PADVIEW_BUTTON, ROUND(290, 106, 14), PAD_X, false, "X"},
    {PADVIEW_BUTTON, ROUND(318, 78, 14), PAD_Y, false, "Y"},
};

const struct padview_part *padview_parts(uint32_t *count) {
    *count = (uint32_t)(sizeof parts / sizeof parts[0]);
    return parts;
}

int32_t padview_pull(const struct padview_part *p, const struct pad_state *s) {
    if (p->kind != PADVIEW_TRIGGER) {
        return 0;
    }
    return ((int32_t)(p->right ? s->right_trigger : s->left_trigger) * 100 + 127) / 255;
}

bool padview_lit(const struct padview_part *p, const struct pad_state *s) {
    if (p->kind == PADVIEW_TRIGGER) {
        return (p->right ? s->right_trigger : s->left_trigger) != 0;
    }
    return (s->buttons & p->button) != 0;
}

void padview_knob(const struct padview_part *p, const struct pad_state *s, int32_t reach, int32_t *dx, int32_t *dy) {
    int32_t x = p->right ? s->right_x : s->left_x, y = p->right ? s->right_y : s->left_y;
    *dx = *dy = 0;
    if (p->kind == PADVIEW_STICK) {
        *dx = x * reach / 32768;
        *dy = -y * reach / 32768;
    }
}
