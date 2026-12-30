/* adjust_test — the picture's brightness, contrast and saturation: the arithmetic the shader does, and the panel. */
#include "adjust.h"
#include "adjust_panel.h"

#include <math.h>
#include <string.h>

#include "check.h"

static bool near(float a, float b) {
    return fabsf(a - b) < 0.002f;
}

static void test_no_adjustment_leaves_the_picture(void) {
    struct adjust none = {{0, 0, 0}};
    struct adjust_uniform u = adjust_uniform_of(&none);
    float rgb[3] = {0.25f, 0.5f, 0.9f};
    CHECK(u.brightness == 0.0f && u.contrast == 1.0f && u.saturation == 1.0f);
    adjust_colour(&u, rgb);
    CHECK(near(rgb[0], 0.25f) && near(rgb[1], 0.5f) && near(rgb[2], 0.9f));
}

static void test_the_sliders_ends(void) {
    struct adjust most = {{100, 100, 100}}, least = {{-100, -100, -100}}, beyond = {{1000, -1000, 250}};
    struct adjust_uniform u = adjust_uniform_of(&most);
    CHECK(near(u.brightness, 0.5f) && near(u.contrast, 2.0f) && near(u.saturation, 3.0f));
    u = adjust_uniform_of(&least);
    CHECK(near(u.brightness, -0.5f) && near(u.contrast, 0.0f) && near(u.saturation, 0.0f));
    u = adjust_uniform_of(&beyond); /* values out of range count as the nearest end */
    CHECK(near(u.brightness, 0.5f) && near(u.contrast, 0.0f) && near(u.saturation, 3.0f));
    CHECK(adjust_clamped(101) == 100 && adjust_clamped(-101) == -100 && adjust_clamped(-7) == -7);
}

static void test_each_adjustment(void) {
    float rgb[3] = {0.2f, 0.5f, 0.8f};
    adjust_colour(&(struct adjust_uniform){0.1f, 1.0f, 1.0f}, rgb); /* brighter: every colour by as much */
    CHECK(near(rgb[0], 0.3f) && near(rgb[1], 0.6f) && near(rgb[2], 0.9f));
    memcpy(rgb, (float[3]){0.2f, 0.5f, 0.8f}, sizeof rgb);
    adjust_colour(&(struct adjust_uniform){0.0f, 2.0f, 1.0f}, rgb); /* contrast: away from middle grey, which stays */
    CHECK(near(rgb[0], 0.0f) && near(rgb[1], 0.5f) && near(rgb[2], 1.0f));
    memcpy(rgb, (float[3]){0.2f, 0.5f, 0.8f}, sizeof rgb);
    adjust_colour(&(struct adjust_uniform){0.0f, 0.0f, 1.0f}, rgb); /* no contrast: all middle grey */
    CHECK(near(rgb[0], 0.5f) && near(rgb[1], 0.5f) && near(rgb[2], 0.5f));
    memcpy(rgb, (float[3]){1.0f, 0.0f, 0.0f}, sizeof rgb);
    adjust_colour(&(struct adjust_uniform){0.0f, 1.0f, 0.0f}, rgb); /* no saturation: red's own grey (BT.709) */
    CHECK(near(rgb[0], 0.2126f) && near(rgb[1], 0.2126f) && near(rgb[2], 0.2126f));
    memcpy(rgb, (float[3]){0.6f, 0.5f, 0.4f}, sizeof rgb);
    adjust_colour(&(struct adjust_uniform){0.0f, 1.0f, 2.0f}, rgb); /* more: twice as far from its grey */
    CHECK(rgb[0] > 0.6f && rgb[2] < 0.4f && near(rgb[0] - rgb[2], 0.4f));
}

static void test_colours_stay_colours(void) {
    float rgb[3] = {0.9f, 0.1f, 0.5f};
    adjust_colour(&(struct adjust_uniform){0.5f, 2.0f, 3.0f}, rgb);
    CHECK(rgb[0] >= 0.0f && rgb[0] <= 1.0f && rgb[1] >= 0.0f && rgb[1] <= 1.0f && rgb[2] >= 0.0f && rgb[2] <= 1.0f);
    adjust_colour(&(struct adjust_uniform){-0.5f, 2.0f, 3.0f}, rgb);
    CHECK(rgb[0] >= 0.0f && rgb[0] <= 1.0f && rgb[1] >= 0.0f && rgb[1] <= 1.0f && rgb[2] >= 0.0f && rgb[2] <= 1.0f);
}

/* The panel at (100, 50): its first slider's line runs from x 218 to 418 at row 100, the next 30 rows lower. */
static void test_the_panels_sliders(void) {
    struct adjust_panel panel = {.open = true, .at = {100, 50, ADJUST_PANEL_W, ADJUST_PANEL_H}, .held = PANEL_NOT_HELD};
    struct adjust values = {{0, 0, 0}};
    int32_t which = -1;
    struct panel_result r = adjust_panel_pointer(&panel, &values, 418, 100, true, true);
    CHECK(r.taken && r.changed && values.value[ADJUST_BRIGHTNESS] == 100 && panel.held == ADJUST_BRIGHTNESS);
    r = adjust_panel_pointer(&panel, &values, 268, 400, false, true); /* dragged far below the panel: still its slider */
    CHECK(r.taken && r.changed && values.value[ADJUST_BRIGHTNESS] == -50);
    r = adjust_panel_pointer(&panel, &values, 268, 400, false, true);
    CHECK(r.taken && !r.changed); /* the same place: nothing new */
    r = adjust_panel_pointer(&panel, &values, 268, 400, false, false); /* let go outside: not the panel's any more */
    CHECK(!r.taken && !r.changed && panel.held == PANEL_NOT_HELD);
    CHECK(adjust_panel_at(&panel, 318, 130, &which) == ADJUST_SLIDER && which == ADJUST_CONTRAST);
    CHECK(adjust_panel_at(&panel, 318, 160, &which) == ADJUST_SLIDER && which == ADJUST_SATURATION);
    CHECK(adjust_panel_at(&panel, 150, 100, &which) == ADJUST_NOTHING); /* a slider's name is not its line */
    r = adjust_panel_pointer(&panel, &values, 150, 100, true, true);
    CHECK(r.taken && !r.changed); /* a press inside that is on nothing: the panel's, and nothing happens */
}

static void test_reset_and_close(void) {
    struct adjust_panel panel = {.open = true, .at = {100, 50, ADJUST_PANEL_W, ADJUST_PANEL_H}, .held = PANEL_NOT_HELD};
    struct adjust values = {{40, -30, 7}};
    struct canvas_rect box = panel_close_box(panel.at);
    struct panel_result r = adjust_panel_pointer(&panel, &values, 120, 50 + ADJUST_PANEL_H - 20, true, true);
    CHECK(r.taken && r.changed && values.value[0] == 0 && values.value[1] == 0 && values.value[2] == 0);
    r = adjust_panel_pointer(&panel, &values, 20, 20, true, true);
    CHECK(!r.taken && panel.open); /* a press outside is not the panel's, and does not shut it */
    r = adjust_panel_pointer(&panel, &values, box.x + 5, box.y + 5, true, true);
    CHECK(r.taken && !r.changed && !panel.open);
    r = adjust_panel_pointer(&panel, &values, 418, 100, true, true);
    CHECK(!r.taken && !r.changed && values.value[ADJUST_BRIGHTNESS] == 0); /* shut: it takes nothing */
}

static void test_the_panel_draws(void) {
    static uint32_t px[640 * 360];
    struct canvas to = {px, 640, 360, 640};
    struct adjust_panel panel = {.open = false, .at = {100, 50, ADJUST_PANEL_W, ADJUST_PANEL_H}, .held = PANEL_NOT_HELD};
    struct adjust values = {{0, 0, 0}};
    adjust_panel_draw(&to, NULL, &panel, &values);
    CHECK(px[100 * 640 + 300] == 0u); /* shut: nothing drawn */
    panel.open = true;
    adjust_panel_draw(&to, NULL, &panel, &values);
    CHECK(px[70 * 640 + 150] >> 24 == 0xffu);          /* the plate hides what is under it */
    CHECK(px[100 * 640 + 250] != px[100 * 640 + 400]); /* the line's filled half and the rest */
    CHECK(px[20 * 640 + 20] == 0u && px[300 * 640 + 300] == 0u); /* nothing outside the panel */
}

int main(void) {
    test_no_adjustment_leaves_the_picture();
    test_the_sliders_ends();
    test_each_adjustment();
    test_colours_stay_colours();
    test_the_panels_sliders();
    test_reset_and_close();
    test_the_panel_draws();
    return failures != 0;
}
