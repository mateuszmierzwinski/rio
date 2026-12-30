/* controls_test — rio-vlc's bar: how a film fits, what a place means, the clock, the picture. */
#include "controls.h"

#include <string.h>

#include "check.h"

static void test_a_film_fits_its_window(void) {
    struct canvas_rect r = controls_fit(1920, 1080, 960, 600);
    CHECK(r.w == 960 && r.h == 540);
    r = controls_fit(1080, 1920, 960, 600);
    CHECK(r.h == 600 && r.w == 336); /* upright: the height binds, the width even */
    r = controls_fit(320, 240, 960, 600);
    CHECK(r.w == 800 && r.h == 600);
    r = controls_fit(0, 0, 640, 360);
    CHECK(r.w == 640 && r.h == 360); /* no size said: what there is room for */
    r = controls_fit(10000, 1, 960, 600);
    CHECK(r.w == 960 && r.h == 2); /* never less than two rows */
}

static void test_places_on_the_bar(void) {
    struct controls c = {.width = 640, .length_ms = 600000, .volume = 50};
    CHECK(controls_at(&c, 320, 12) == CONTROLS_SEEK && controls_at(&c, 2, 12) == CONTROLS_NOTHING);
    CHECK(controls_at(&c, 30, 40) == CONTROLS_PLAY && controls_at(&c, 200, 40) == CONTROLS_NOTHING);
    CHECK(controls_at(&c, 600, 40) == CONTROLS_VOLUME && controls_at(&c, 600, 70) == CONTROLS_NOTHING);
    CHECK(controls_at(&c, -1, 12) == CONTROLS_NOTHING && controls_at(&c, 640, 12) == CONTROLS_NOTHING);
    CHECK(controls_seek_ms(&c, 16) == 0 && controls_seek_ms(&c, 624) == 600000 && controls_seek_ms(&c, 320) == 300000);
    CHECK(controls_seek_ms(&c, -50) == 0 && controls_seek_ms(&c, 9999) == 600000);
    c.length_ms = 0;
    CHECK(controls_seek_ms(&c, 320) == 0); /* a length not known: nowhere to seek */
    CHECK(controls_volume_at(&c, 640 - 16 - 96) == 0 && controls_volume_at(&c, 640 - 16) == 100);
    CHECK(controls_volume_at(&c, 640 - 16 - 48) == 50 && controls_volume_at(&c, 0) == 0);
}

static void test_the_buttons(void) {
    struct controls c = {.width = 504}; /* the narrowest bar the player makes */
    CHECK(controls_at(&c, 12, 40) == CONTROLS_PLAY && controls_at(&c, 49, 40) == CONTROLS_PLAY);
    CHECK(controls_at(&c, 50, 40) == CONTROLS_STOP && controls_at(&c, 87, 40) == CONTROLS_STOP);
    CHECK(controls_at(&c, 88, 40) == CONTROLS_LOOP && controls_at(&c, 125, 40) == CONTROLS_LOOP);
    CHECK(controls_at(&c, 126, 40) == CONTROLS_NOTHING && controls_at(&c, 11, 40) == CONTROLS_NOTHING);
    CHECK(controls_at(&c, 70, 12) == CONTROLS_SEEK);   /* above the buttons the seek line still is */
    CHECK(controls_at(&c, 300, 40) == CONTROLS_NOTHING); /* the clock's place, well short of the volume */
    CHECK(controls_at(&c, 504 - 16 - 96 - 8, 40) == CONTROLS_VOLUME && controls_at(&c, 504 - 16 - 96 - 9, 40) == CONTROLS_NOTHING);
}

static void test_the_clock(void) {
    char clock[CONTROLS_CLOCK];
    controls_clock(clock, 62000, 0);
    CHECK(strcmp(clock, "1:02") == 0);
    controls_clock(clock, 3723000, 7200000);
    CHECK(strcmp(clock, "1:02:03 / 2:00:00") == 0);
    controls_clock(clock, -5, 596000);
    CHECK(strcmp(clock, "0:00 / 9:56") == 0);
    controls_clock(clock, 359999000ll * 1000, 359999000ll * 1000);
    CHECK(strlen(clock) < CONTROLS_CLOCK); /* absurd times are cut, not overrun */
}

static void test_the_bar_draws(void) {
    static uint32_t px[640 * 100];
    struct canvas to = {px, 640, 100, 640};
    struct controls c = {.width = 640, .length_ms = 1000, .time_ms = 500, .volume = 80, .playing = true};
    memset(px, 0x55, sizeof px);
    controls_draw(&to, 20, NULL, &c);
    CHECK(px[0] == 0x55555555u && px[19 * 640 + 5] == 0x55555555u); /* nothing above the bar */
    CHECK(px[25 * 640 + 5] == 0u);                                   /* the bar's ground is clear */
    CHECK(px[(20 + 12) * 640 + 100] != 0u && px[(20 + 12) * 640 + 100] != px[(20 + 12) * 640 + 500]); /* played and not yet */
    CHECK(px[(20 + 43) * 640 + 30] != 0u); /* the button */
    c.lit = CONTROLS_SEEK, c.playing = false, c.length_ms = 0;
    controls_draw(&to, 20, NULL, &c);
    CHECK(px[(20 + 12) * 640 + 16] != 0u);
}

static void test_stop_and_loop_draw(void) {
    static uint32_t px[640 * 100];
    struct canvas to = {px, 640, 100, 640};
    struct controls c = {.width = 640, .length_ms = 1000, .volume = 80};
    uint32_t loop_off, square;
    controls_draw(&to, 20, NULL, &c);
    square = px[(20 + 28 + 15) * 640 + 16 + 38 + 15]; /* the middle of the stop button: its square */
    loop_off = px[(20 + 28 + 26) * 640 + 16 + 76 + 15]; /* low on the loop button: its plate */
    CHECK(square == canvas_rgba(255, 255, 255, 255) && loop_off != 0u);
    c.looping = true;
    controls_draw(&to, 20, NULL, &c);
    CHECK(px[(20 + 28 + 26) * 640 + 16 + 76 + 15] != loop_off); /* the plate says whether it loops */
    CHECK(px[25 * 640 + 300] == 0u);                            /* in a window the bar has no ground */
    c.over_picture = true;
    controls_draw(&to, 20, NULL, &c);
    CHECK(px[25 * 640 + 300] != 0u && px[19 * 640 + 300] == 0u); /* over a film it has one, and only the bar's rows */
}

int main(void) {
    test_a_film_fits_its_window();
    test_places_on_the_bar();
    test_the_buttons();
    test_the_clock();
    test_the_bar_draws();
    test_stop_and_loop_draw();
    return failures != 0;
}
