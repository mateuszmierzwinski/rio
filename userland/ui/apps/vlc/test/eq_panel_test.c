/* eq_panel_test — rio-vlc's equalizer panel and the sliders it is made of. */
#include "eq_panel.h"
#include "slider.h"

#include <math.h>
#include <string.h>

#include "check.h"

static bool near(float a, float b) {
    return fabsf(a - b) < 0.01f;
}

static void test_a_lying_slider(void) {
    struct slider s = {.x = 100, .y = 50, .length = 200, .least = -100.0f, .most = 100.0f};
    CHECK(slider_knob(&s, -100.0f) == 0 && slider_knob(&s, 0.0f) == 100 && slider_knob(&s, 100.0f) == 200);
    CHECK(slider_knob(&s, 500.0f) == 200 && slider_knob(&s, -500.0f) == 0); /* past an end: the end */
    CHECK(near(slider_value_at(&s, 100, 50), -100.0f) && near(slider_value_at(&s, 250, 50), 50.0f));
    CHECK(near(slider_value_at(&s, 9999, 0), 100.0f) && near(slider_value_at(&s, -9999, 0), -100.0f));
    CHECK(slider_holds(&s, 100, 50) && slider_holds(&s, 91, 59) && slider_holds(&s, 309, 41));
    CHECK(!slider_holds(&s, 89, 50) && !slider_holds(&s, 200, 61) && !slider_holds(&s, 311, 50));
}

static void test_an_upright_slider(void) {
    struct slider s = {.x = 40, .y = 20, .length = 100, .upright = true, .least = -20.0f, .most = 20.0f};
    struct slider nothing = {.x = 0, .y = 0, .length = 0, .least = 5.0f, .most = 5.0f};
    CHECK(slider_knob(&s, 20.0f) == 0 && slider_knob(&s, 0.0f) == 50 && slider_knob(&s, -20.0f) == 100); /* most at the top */
    CHECK(near(slider_value_at(&s, 40, 20), 20.0f) && near(slider_value_at(&s, 40, 120), -20.0f));
    CHECK(near(slider_value_at(&s, 500, 95), -10.0f)); /* only the height matters while it is dragged */
    CHECK(slider_holds(&s, 45, 70) && !slider_holds(&s, 55, 70) && !slider_holds(&s, 40, 135));
    CHECK(slider_knob(&nothing, 5.0f) == 0 && near(slider_value_at(&nothing, 3, 3), 5.0f)); /* no length, no span: no division */
}

static void test_band_labels(void) {
    char label[EQ_LABEL];
    eq_band_label(label, 60.0f);
    CHECK(strcmp(label, "60") == 0);
    eq_band_label(label, 310.0f);
    CHECK(strcmp(label, "310") == 0);
    eq_band_label(label, 1000.0f);
    CHECK(strcmp(label, "1k") == 0);
    eq_band_label(label, 16000.0f);
    CHECK(strcmp(label, "16k") == 0);
    eq_band_label(label, -1.0f); /* VLC's answer for a band that is none */
    CHECK(strcmp(label, "0") == 0);
    eq_band_label(label, 1e12f);
    CHECK(strcmp(label, "0") == 0);
}

/* Three bands and two presets, as VLC might say them. */
static struct eq_facts some_facts(void) {
    struct eq_facts f = {.bands = 3, .hz = {60.0f, 1000.0f, 16000.0f}, .presets = 2};
    f.preset[0] = (struct eq_preset){.name = "Flat", .preamp = 12.0f};
    f.preset[1] = (struct eq_preset){.name = "Full bass", .preamp = 5.0f, .amp = {9.5f, 2.0f, -7.0f}};
    return f;
}

static struct eq_panel a_panel(void) {
    return (struct eq_panel){.open = true, .at = {100, 50, EQ_PANEL_W, EQ_PANEL_H}, .held = PANEL_NOT_HELD};
}

static void test_presets(void) {
    struct eq_facts f = some_facts();
    struct eq e = {0};
    eq_use_preset(&e, &f, 1);
    CHECK(e.preset == 1 && near(e.preamp, 5.0f) && near(e.amp[0], 9.5f) && near(e.amp[2], -7.0f) && !e.on);
    eq_use_preset(&e, &f, 2); /* no such preset: nothing changes */
    CHECK(e.preset == 1 && near(e.amp[0], 9.5f));
}

/* The panel at (100, 50): the switch from (114, 84), the chooser from (190, 84); slider n's line is at
 * x 134 + 40 n, from row 126 (+20 dB) down to row 244 (-20 dB). */
static void test_the_switch_and_the_sliders(void) {
    struct eq_facts f = some_facts();
    struct eq_panel panel = a_panel();
    struct eq e = {0};
    int32_t index = -1;
    struct panel_result r = eq_panel_pointer(&panel, &f, &e, 120, 90, true, true);
    CHECK(r.taken && r.changed && e.on);
    r = eq_panel_pointer(&panel, &f, &e, 120, 90, false, false);
    CHECK(r.taken && !r.changed); /* the pointer over the panel with no button: the panel's, nothing done */
    r = eq_panel_pointer(&panel, &f, &e, 120, 90, true, true);
    CHECK(r.changed && !e.on);
    CHECK(eq_panel_at(&panel, &f, 134, 185, &index) == EQ_SLIDER && index == EQ_PREAMP);
    CHECK(eq_panel_at(&panel, &f, 134 + 120, 185, &index) == EQ_SLIDER && index == 3);
    CHECK(eq_panel_at(&panel, &f, 134 + 160, 185, &index) == EQ_NOTHING); /* VLC said three bands: no fourth slider */
    r = eq_panel_pointer(&panel, &f, &e, 134 + 40, 126, true, true); /* the first band, at its top */
    CHECK(r.taken && r.changed && near(e.amp[0], 20.0f) && e.on && e.preset == EQ_OWN && panel.held == 1);
    r = eq_panel_pointer(&panel, &f, &e, 600, 185, false, true); /* dragged out of the panel, to the line's middle */
    CHECK(r.taken && r.changed && near(e.amp[0], 0.0f));
    r = eq_panel_pointer(&panel, &f, &e, 600, 9999, false, true);
    CHECK(near(e.amp[0], -20.0f)); /* never past VLC's -20 dB */
    r = eq_panel_pointer(&panel, &f, &e, 600, 185, false, false);
    CHECK(!r.taken && panel.held == PANEL_NOT_HELD && near(e.amp[0], -20.0f)); /* let go: the value stays */
    r = eq_panel_pointer(&panel, &f, &e, 134, 244, true, true);
    CHECK(near(e.preamp, -20.0f) && near(e.amp[1], 0.0f)); /* the preamp is slider 0; the others are not touched */
}

static void test_choosing_a_preset(void) {
    struct eq_facts f = some_facts();
    struct eq_panel panel = a_panel();
    struct eq e = {0};
    int32_t index = -1;
    struct panel_result r = eq_panel_pointer(&panel, &f, &e, 200, 90, true, true);
    CHECK(r.taken && !r.changed && panel.choosing); /* the names show: nothing is heard differently yet */
    CHECK(eq_panel_at(&panel, &f, 120, 130, &index) == EQ_PRESET && index == 0);
    CHECK(eq_panel_at(&panel, &f, 120, 130 + 24, &index) == EQ_PRESET && index == 1);
    CHECK(eq_panel_at(&panel, &f, 120, 130 + 48, &index) == EQ_NOTHING); /* two presets: no third name */
    r = eq_panel_pointer(&panel, &f, &e, 120, 130 + 24, true, true);
    CHECK(r.changed && e.preset == 1 && e.on && near(e.amp[0], 9.5f) && !panel.choosing);
    r = eq_panel_pointer(&panel, &f, &e, 200, 90, false, false);
    r = eq_panel_pointer(&panel, &f, &e, 200, 90, true, true);
    r = eq_panel_pointer(&panel, &f, &e, 200, 90, false, false);
    r = eq_panel_pointer(&panel, &f, &e, 200, 90, true, true);
    CHECK(!panel.choosing && e.preset == 1); /* the chooser pressed twice: the names are put away, nothing chosen */
}

static void test_close_and_outside(void) {
    struct eq_facts f = some_facts();
    struct eq_panel panel = a_panel();
    struct eq e = {0};
    struct canvas_rect box = panel_close_box(panel.at);
    struct panel_result r = eq_panel_pointer(&panel, &f, &e, 20, 20, true, true);
    CHECK(!r.taken && !r.changed && panel.open); /* a press outside: not the panel's */
    panel.choosing = true;
    r = eq_panel_pointer(&panel, &f, &e, box.x + 4, box.y + 4, true, true);
    CHECK(r.taken && !r.changed && !panel.open && !panel.choosing);
    r = eq_panel_pointer(&panel, &f, &e, 120, 90, true, true);
    CHECK(!r.taken && !e.on); /* shut: it takes nothing */
}

static void test_the_panel_draws(void) {
    static uint32_t px[640 * 360];
    struct canvas to = {px, 640, 360, 640};
    struct eq_facts f = some_facts();
    struct eq_panel panel = a_panel();
    struct eq e = {.on = true, .preset = 1, .amp = {20.0f, 0.0f, -20.0f}};
    uint32_t plate;
    panel.open = false;
    eq_panel_draw(&to, NULL, &panel, &f, &e);
    CHECK(px[150 * 640 + 300] == 0u); /* shut: nothing drawn */
    panel.open = true;
    eq_panel_draw(&to, NULL, &panel, &f, &e);
    plate = px[(50 + 225) * 640 + 300];
    CHECK(plate >> 24 == 0xffu && px[20 * 640 + 20] == 0u && px[300 * 640 + 300] == 0u); /* a plate, and nothing outside it */
    CHECK(px[150 * 640 + 174] != plate && px[150 * 640 + 254] != plate); /* band 1 is filled from its top; band 3's line is there */
    CHECK(px[150 * 640 + 174] != px[150 * 640 + 254]);                  /* and band 3, at its bottom, is not filled there */
    CHECK(px[150 * 640 + 334] == plate);                                /* no fourth band */
    panel.choosing = true;
    memset(px, 0, sizeof px);
    eq_panel_draw(&to, NULL, &panel, &f, &e);
    CHECK(px[(130 + 24 + 12) * 640 + 180] != plate && px[(130 + 12) * 640 + 180] == plate); /* the preset in use is marked */
}

int main(void) {
    test_a_lying_slider();
    test_an_upright_slider();
    test_band_labels();
    test_presets();
    test_the_switch_and_the_sliders();
    test_choosing_a_preset();
    test_close_and_outside();
    test_the_panel_draws();
    return failures != 0;
}
