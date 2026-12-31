/* volsheet_test — the volume sheet: where it opens, what its places mean, what its slider says. */
#include "check.h"
#include "volsheet.h"

static const struct canvas_rect screen = {0, 0, 1280, 720};

static void test_it_opens_under_the_panel_on_the_screen(void) {
    struct canvas_rect panel = {1126, 0, 154, 225}, at = volsheet_place(panel, screen);
    CHECK(at.w == VOLSHEET_WIDTH && at.h == VOLSHEET_HEIGHT);
    CHECK(at.x + at.w == 1280 - 8 && at.y == panel.y + panel.h + 8); /* under the tab, a little in from the screen's edge */
    at = volsheet_place((struct canvas_rect){0, 0, 154, 225}, screen); /* a panel at the left edge */
    CHECK(at.x >= 8 && at.x + at.w <= 1280);
    at = volsheet_place((struct canvas_rect){1126, 0, 154, 720}, screen); /* a panel down to the screen's foot: over its last rows */
    CHECK(at.x + at.w <= 1280 - 8 && at.y + at.h == 720 - 8);
    at = volsheet_place(panel, (struct canvas_rect){0, 0, 100, 50}); /* no screen to speak of: it does not move */
    CHECK(at.w == VOLSHEET_WIDTH && at.x == panel.x + panel.w - VOLSHEET_WIDTH);
}

static void test_what_a_place_is(void) {
    CHECK(volsheet_part_at(100, 44) == VOLSHEET_SLIDER && volsheet_part_at(2, 30) == VOLSHEET_SLIDER);
    CHECK(volsheet_part_at(100, 80) == VOLSHEET_LINK_ROW && volsheet_part_at(100, 95) == VOLSHEET_LINK_ROW);
    CHECK(volsheet_part_at(100, 10) == VOLSHEET_NOTHING && volsheet_part_at(100, 62) == VOLSHEET_NOTHING);
    CHECK(volsheet_part_at(-1, 44) == VOLSHEET_NOTHING && volsheet_part_at(VOLSHEET_WIDTH, 44) == VOLSHEET_NOTHING);
    CHECK(volsheet_part_at(100, -1) == VOLSHEET_NOTHING && volsheet_part_at(100, VOLSHEET_HEIGHT) == VOLSHEET_NOTHING);
}

static void test_what_the_slider_says(void) {
    CHECK(volsheet_percent_at(14) == 0 && volsheet_percent_at(0) == 0 && volsheet_percent_at(-500) == 0);
    CHECK(volsheet_percent_at(VOLSHEET_WIDTH - 14) == 100 && volsheet_percent_at(5000) == 100);
    CHECK(volsheet_percent_at(VOLSHEET_WIDTH / 2) == 50);
    for (int32_t x = 0; x < VOLSHEET_WIDTH; x++) { /* never backwards, never past the ends */
        CHECK(volsheet_percent_at(x + 1) >= volsheet_percent_at(x) && volsheet_percent_at(x) <= 100);
    }
}

/* The picture: the filled part of the slider grows with the volume, and nothing is drawn outside the surface. */
static void test_the_picture(void) {
    static uint32_t px[VOLSHEET_WIDTH * VOLSHEET_HEIGHT + 2];
    struct canvas c = {.px = px + 1, .width = VOLSHEET_WIDTH, .height = VOLSHEET_HEIGHT, .stride = VOLSHEET_WIDTH};
    uint32_t at_20, at_80;
    px[0] = px[VOLSHEET_WIDTH * VOLSHEET_HEIGHT + 1] = 0x12345678u;
    volsheet_draw(&c, NULL, 20, false);
    at_20 = c.px[46 * VOLSHEET_WIDTH + 120];
    volsheet_draw(&c, NULL, 80, true);
    at_80 = c.px[46 * VOLSHEET_WIDTH + 120];
    CHECK(at_20 != at_80); /* the middle of the track: empty at 20, filled at 80 */
    volsheet_draw(&c, NULL, 4000000000u, false); /* a volume that is no percent */
    CHECK(px[0] == 0x12345678u && px[VOLSHEET_WIDTH * VOLSHEET_HEIGHT + 1] == 0x12345678u);
}

int main(void) {
    RUN(test_it_opens_under_the_panel_on_the_screen);
    RUN(test_what_a_place_is);
    RUN(test_what_the_slider_says);
    RUN(test_the_picture);
    return check_failures != 0;
}
