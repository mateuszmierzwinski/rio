/* What a program drew reaches what the desktop reads only where it was said to have changed, and never past either picture. */
#include "ui.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

int main(void) {
    static uint32_t drawn_px[8 * 6], shown_px[10 * 6 + 2];
    struct canvas drawn = {drawn_px, 8, 6, 8}, shown = {shown_px + 1, 8, 6, 10}; /* another row length, and a word each side to guard */
    for (int i = 0; i < 48; i++) {
        drawn_px[i] = 0xff000000u | (uint32_t)i;
    }
    shown_px[0] = shown_px[61] = 0xdeadbeefu;
    ui_copy_shown(&shown, &drawn, (struct canvas_rect){2, 1, 3, 2});
    CHECK(shown.px[1 * 10 + 2] == drawn_px[1 * 8 + 2] && shown.px[2 * 10 + 4] == drawn_px[2 * 8 + 4]);
    CHECK(shown.px[1 * 10 + 1] == 0 && shown.px[1 * 10 + 5] == 0 && shown.px[0 * 10 + 2] == 0 && shown.px[3 * 10 + 2] == 0); /* nothing around it */
    ui_copy_shown(&shown, &drawn, (struct canvas_rect){-5, -5, 100, 100}); /* more than there is: what there is */
    CHECK(shown.px[0] == drawn_px[0] && shown.px[5 * 10 + 7] == drawn_px[47] && shown.px[8] == 0); /* the row's spare words stay */
    CHECK(shown_px[0] == 0xdeadbeefu && shown_px[61] == 0xdeadbeefu);
    memset(shown_px + 1, 0, 60 * sizeof(uint32_t));
    ui_copy_shown(&shown, &drawn, (struct canvas_rect){3, 3, 0, 2});
    ui_copy_shown(&shown, &drawn, (struct canvas_rect){9, 9, 4, 4});
    ui_copy_shown(&shown, &drawn, (struct canvas_rect){3, 3, -2, -2});
    CHECK(shown.px[3 * 10 + 3] == 0); /* nothing of nothing */
    return failures == 0 ? 0 : 1;
}
