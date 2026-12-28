#include "scene.h"

#include <stdlib.h>

#include "check.h"
#include "rects.h"

#define W 320
#define H 200
#define PAPER 0xff406080u

static uint32_t back_px[W * H], paper_px[W * H];
static struct canvas back = {back_px, W, H, W}, paper = {paper_px, W, H, W};
static struct scene s;
static uint32_t shown;

static void count(void *ctx, struct canvas_rect r) {
    (void)ctx, (void)r;
    shown++;
}

static void fresh(void) {
    for (int i = 0; i < W * H; i++) {
        paper_px[i] = PAPER;
    }
    scene_close_all(&s);
    scene_init(&s, back, &paper);
}

static uint32_t compose(void) {
    shown = 0;
    return scene_compose(&s, count, NULL);
}

/* An opaque window of one colour (its glass hidden under it). */
static uint32_t opaque(struct canvas_rect at, uint32_t color) {
    uint32_t id = scene_open(&s, at);
    struct canvas *c = scene_surface(&s, id);
    canvas_fill(c, (struct canvas_rect){0, 0, c->width, c->height}, color);
    return id;
}

static void test_the_wallpaper_alone(void) {
    fresh();
    CHECK(compose() == 1 && shown == 1);
    CHECK(canvas_get(&back, 0, 0) == PAPER && canvas_get(&back, W - 1, H - 1) == PAPER);
    CHECK(compose() == 0); /* nothing changed: nothing done */
}

static void test_a_window_with_its_shadow(void) {
    fresh();
    opaque((struct canvas_rect){100, 50, 80, 60}, 0xffff0000u);
    compose();
    CHECK(canvas_get(&back, 140, 80) == 0xffff0000u);
    CHECK(canvas_get(&back, 10, 10) == PAPER);
    CHECK((canvas_get(&back, 140, 115) & 0xffu) < (PAPER & 0xffu)); /* below: darker */
}

static void test_moving_restores_what_was_under(void) {
    uint32_t id;
    fresh();
    id = opaque((struct canvas_rect){20, 20, 60, 40}, 0xff00ff00u);
    compose();
    scene_move(&s, id, 200, 120);
    compose();
    CHECK(canvas_get(&back, 50, 40) == PAPER && canvas_get(&back, 230, 140) == 0xff00ff00u);
    scene_move(&s, id, 200, 120);
    CHECK(compose() == 0); /* a move to where it is changes nothing */
}

static void test_order_and_raising(void) {
    uint32_t a, b;
    fresh();
    a = opaque((struct canvas_rect){50, 50, 100, 80}, 0xffff0000u);
    b = opaque((struct canvas_rect){100, 80, 100, 80}, 0xff0000ffu);
    compose();
    CHECK(canvas_get(&back, 120, 100) == 0xff0000ffu);
    scene_raise(&s, a);
    compose();
    CHECK(canvas_get(&back, 120, 100) == 0xffff0000u);
    scene_close(&s, a);
    compose();
    CHECK(canvas_get(&back, 120, 100) == 0xff0000ffu && canvas_get(&back, 60, 60) == PAPER);
    CHECK(scene_surface(&s, a) == NULL && scene_surface(&s, b) != NULL);
    scene_raise(&s, a), scene_close(&s, a), scene_move(&s, a, 0, 0); /* closed: no effect */
}

/* A clear window shows frosted glass of what is below it: of the wallpaper,
 * and over a red window, of red. */
static void test_glass_lenses_what_is_below(void) {
    uint32_t below, glassy;
    fresh();
    glassy = scene_open(&s, (struct canvas_rect){180, 40, 100, 60});
    compose();
    uint32_t over_paper = canvas_get(&back, 230, 70);
    CHECK(over_paper != PAPER && (over_paper >> 24) == 0xffu);
    below = opaque((struct canvas_rect){150, 20, 160, 120}, 0xffc00000u);
    scene_raise(&s, glassy);
    compose();
    uint32_t over_red = canvas_get(&back, 230, 70);
    CHECK((over_red >> 16 & 0xffu) > (over_red & 0xffu) + 40u); /* red shows through */
    scene_close(&s, below);
    compose();
    CHECK(canvas_get(&back, 230, 70) == over_paper); /* and back again */
}

static void test_damage_is_merged_and_bounded(void) {
    fresh();
    compose();
    scene_damage(&s, (struct canvas_rect){0, 0, 10, 10});
    scene_damage(&s, (struct canvas_rect){5, 5, 10, 10});
    CHECK(s.damaged == 1 && s.damage[0].w == 15);
    for (int i = 0; i < 40; i++) {
        scene_damage(&s, (struct canvas_rect){20 + i * 7, 100, 3, 3});
    }
    CHECK(s.damaged <= SCENE_DAMAGE_MAX);
    scene_damage(&s, (struct canvas_rect){W + 5, 0, 10, 10}); /* off the screen: nothing */
    CHECK(s.damaged <= SCENE_DAMAGE_MAX);
    compose();
    CHECK(s.damaged == 0);
}

static void test_bad_windows_are_refused(void) {
    fresh();
    CHECK(scene_open(&s, (struct canvas_rect){0, 0, 0, 10}) == 0);
    CHECK(scene_open(&s, (struct canvas_rect){0, 0, 100000, 10}) == 0);
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        CHECK(scene_open(&s, (struct canvas_rect){0, 0, 4, 4}) != 0);
    }
    CHECK(scene_open(&s, (struct canvas_rect){0, 0, 4, 4}) == 0);
    CHECK(scene_surface(&s, 0) == NULL && scene_surface(&s, 999) == NULL);
}

/* A change inside a window damages that part of the screen only. */
static void test_a_change_inside_a_window(void) {
    uint32_t id;
    fresh();
    id = opaque((struct canvas_rect){100, 50, 80, 60}, 0xffff0000u);
    compose();
    scene_window_changed(&s, id, (struct canvas_rect){10, 10, 5, 5});
    CHECK(s.damaged == 1 && s.damage[0].x == 110 && s.damage[0].w == 5);
    scene_window_changed(&s, id, (struct canvas_rect){70, 50, 100, 100}); /* clipped to the window */
    CHECK(rect_intersect(s.damage[s.damaged - 1], (struct canvas_rect){100, 50, 80, 60}).w > 0);
}

/* A window's own change leaves its glass and those below alone; a window
 * above sees it. */
static void test_glass_follows_only_what_is_below(void) {
    uint32_t low, high;
    fresh();
    low = scene_open(&s, (struct canvas_rect){40, 40, 120, 80});
    high = scene_open(&s, (struct canvas_rect){60, 60, 120, 80});
    compose();
    scene_window_changed(&s, high, (struct canvas_rect){0, 0, 120, 80});
    CHECK(s.damaged == 1 && s.origin[0] == 1);
    scene_window_changed(&s, low, (struct canvas_rect){50, 30, 20, 20});
    CHECK(s.origin[0] == 0); /* merged: from the lower */
    compose();
    scene_damage_from(&s, (struct canvas_rect){0, 0, 10, 10}, (int32_t)SCENE_WINDOWS_MAX);
    CHECK(s.origin[0] == (int32_t)SCENE_WINDOWS_MAX);
    compose();
}

/* A window that said its content and drew no pixels is painted from its list when a glass above it
 * is made from what lies under it, and only then. */
static void test_a_glass_reads_what_was_said_below(void) {
    struct canvas_item items[2];
    struct canvas_list said;
    uint32_t low, far;
    fresh();
    canvas_list_init(&said, items, 2, NULL, 0);
    canvas_list_fill(&said, (struct canvas_rect){0, 0, 120, 80}, 0xff204060u);
    low = scene_open(&s, (struct canvas_rect){40, 40, 120, 80});
    far = scene_open(&s, (struct canvas_rect){240, 150, 60, 40});
    (void)scene_open(&s, (struct canvas_rect){60, 60, 120, 80}); /* the glass above `low` */
    compose();
    scene_say(&s, low, &said, true);
    scene_say(&s, far, &said, true);
    CHECK(canvas_get(scene_surface(&s, low), 60, 40) != 0xff204060u);
    compose();
    CHECK(canvas_get(scene_surface(&s, low), 60, 40) == 0xff204060u); /* under the glass's patch: painted */
    CHECK(scene_has_unpainted(&s) && canvas_get(scene_surface(&s, far), 5, 5) != 0xff204060u); /* under no glass: left */
    scene_say(&s, low, NULL, false), scene_say(&s, far, NULL, false);
}

/* A hidden window is not composed, and its moves damage nothing; shown again
 * it is composed where it now is. */
static void test_a_hidden_window(void) {
    uint32_t id;
    fresh();
    id = opaque((struct canvas_rect){50, 50, 60, 40}, 0xff00ff00u);
    compose();
    scene_hide(&s, id, true);
    compose();
    CHECK(canvas_get(&back, 70, 70) == PAPER);
    scene_move(&s, id, 150, 100);
    CHECK(s.damaged == 0);
    scene_hide(&s, id, false);
    compose();
    CHECK(canvas_get(&back, 170, 120) == 0xff00ff00u && canvas_get(&back, 70, 70) == PAPER);
}

/* A tabbed window: the veil lightens its glass, the tab's shape is cut out of
 * it (the wallpaper shows right of the tab), and its shadow follows the tab. */
static void test_a_tabbed_window_is_veiled_and_shaped(void) {
    uint32_t id, clear;
    fresh();
    clear = scene_open(&s, (struct canvas_rect){40, 40, 200, 120}); /* a surface left clear: glass alone */
    compose();
    uint32_t plain = canvas_get(&back, 140, 120);
    s.veil = 0xb9b9b9b9u;
    scene_set_tab(&s, clear, (struct canvas_tab){.width = 60, .height = 24, .flare = 10, .corner = 6});
    compose();
    CHECK((canvas_get(&back, 140, 120) & 0xffu) > (plain & 0xffu) + 40u); /* the body: veiled, lighter */
    CHECK((canvas_get(&back, 70, 50) & 0xffu) > (plain & 0xffu) + 40u);   /* the tab: the same */
    CHECK(canvas_get(&back, 200, 45) == PAPER);                            /* right of the tab: the wallpaper */
    id = opaque((struct canvas_rect){10, 170, 20, 20}, 0xff00ff00u);       /* the scene still works around it */
    compose();
    CHECK(canvas_get(&back, 20, 180) == 0xff00ff00u && id != 0);
}

/* A bare window (a program drawing its own title bar and shadow): no glass,
 * no shadow, no tab; where its pixels are clear the wallpaper shows as it
 * is, and it stays bare through a resize. */
static void test_a_bare_window_is_only_its_pixels(void) {
    static uint32_t px[80 * 60], bigger[100 * 70];
    struct canvas mine = {px, 80, 60, 80};
    uint32_t id;
    fresh();
    for (int i = 0; i < 80 * 60; i++) {
        px[i] = i < 80 * 10 ? 0u : 0xff00ff00u; /* ten clear rows: a program's shadow margin */
    }
    id = scene_open_on(&s, (struct canvas_rect){100, 50, 80, 60}, mine, true);
    scene_set_bare(&s, id);
    scene_set_tab(&s, id, (struct canvas_tab){60, 20, 8, 6});
    compose();
    CHECK(canvas_get(&back, 140, 52) == PAPER);       /* clear: no glass, no veil */
    CHECK(canvas_get(&back, 140, 80) == 0xff00ff00u); /* its own pixels */
    CHECK(canvas_get(&back, 140, 115) == PAPER);      /* below it: no shadow */
    CHECK(s.window[s.order[0]].tab.height == 0 && s.window[s.order[0]].glass.px == NULL);
    CHECK(scene_window_contains(&s.window[s.order[0]], 101, 51)); /* no inner part yet: all of it */
    scene_set_inner(&s, id, (struct canvas_rect){0, 10, 80, 50});
    CHECK(!scene_window_contains(&s.window[s.order[0]], 140, 52)); /* the clear rows let clicks through */
    CHECK(scene_window_contains(&s.window[s.order[0]], 140, 60));
    CHECK(scene_resize(&s, id, (struct canvas){bigger, 100, 70, 100}) == 0 && s.window[s.order[0]].bare &&
          s.window[s.order[0]].shadow.px == NULL);
}

/* A program fills its whole rectangle; under a tab its body's three round
 * corners show through the frame's roundness, not square (Matt, 2026-12-23). */
static void test_a_programs_surface_is_rounded_at_the_foot(void) {
    static uint32_t px[120 * 100];
    struct canvas_rect at = {60, 40, 120, 100};
    fresh();
    for (int i = 0; i < 120 * 100; i++) {
        px[i] = 0xffff0000u;
    }
    uint32_t id = scene_open_on(&s, at, (struct canvas){px, 120, 100, 120}, true);
    scene_set_tab(&s, id, (struct canvas_tab){.width = 60, .height = 24, .flare = 12});
    compose();
    CHECK(id != 0 && back_px[(40 + 99) * W + 60] != 0xffff0000u);       /* the corner's tip: not the program's */
    CHECK(back_px[(40 + 99) * W + 60 + 119] != 0xffff0000u);
    CHECK(back_px[(40 + 99) * W + 60 + 60] == 0xffff0000u);             /* the foot's middle: all of it */
    CHECK(back_px[(40 + 60) * W + 60] == 0xffff0000u);                  /* the side above the corner */
    CHECK(back_px[(40 + 99 - 11) * W + 60 + 11] == 0xffff0000u);        /* inside the corner's curve */
    CHECK(back_px[(40 + 10) * W + 60 + 100] != 0xffff0000u);            /* beside the tab: never the program's */
    CHECK(back_px[(40 + 24) * W + 60 + 119] != 0xffff0000u);            /* the body's top right corner: round too */
    CHECK(back_px[(40 + 24) * W + 60 + 60] == 0xffff0000u);             /* the body's first row, past the tab */
    scene_close(&s, id);
}

/* A picture the GPU drew is XRGB: its fourth byte is no alpha. Shown as
 * opaque it is copied (a byte of 0 there is still the picture's colour, and
 * the corners stay round); only the changed part is composed again; and a
 * surface of another size is refused. */
static void test_a_shown_picture_is_copied_not_blended(void) {
    static uint32_t first[120 * 100], second[120 * 100];
    struct canvas_rect at = {60, 40, 120, 100};
    fresh();
    for (int i = 0; i < 120 * 100; i++) {
        first[i] = 0xffff0000u, second[i] = 0x0000ff00u; /* green with nothing in its fourth byte */
    }
    uint32_t id = scene_open_on(&s, at, (struct canvas){first, 120, 100, 120}, true);
    scene_set_tab(&s, id, (struct canvas_tab){.width = 60, .height = 24, .flare = 12});
    compose();
    CHECK(scene_show(&s, id, (struct canvas){second, 120, 100, 120}, true, (struct canvas_rect){20, 40, 30, 20}) == 0);
    compose();
    CHECK((back_px[(40 + 50) * W + 60 + 30] & 0xffffffu) == 0x00ff00u);   /* inside what changed: the new picture */
    CHECK(back_px[(40 + 80) * W + 60 + 100] == 0xffff0000u);              /* outside it: not composed again */
    CHECK(scene_show(&s, id, (struct canvas){second, 120, 100, 120}, true, (struct canvas_rect){0, 0, 120, 100}) == 0);
    compose();
    CHECK((back_px[(40 + 80) * W + 60 + 100] & 0xffffffu) == 0x00ff00u);  /* all of it now */
    CHECK((back_px[(40 + 99) * W + 60] & 0xffffffu) != 0x00ff00u);        /* the corner's tip is still round */
    CHECK(scene_show(&s, id, (struct canvas){second, 121, 100, 121}, true, (struct canvas_rect){0, 0, 121, 100}) == -1);
    scene_close(&s, id);
}

/* The panel under the windows (they cover it) or above them all. */
static void test_the_panel_under_or_over_the_windows(void) {
    static uint32_t panel_px[40 * 60], win_px[80 * 50];
    struct canvas panel = {panel_px, 40, 60, 40};
    fresh();
    for (int i = 0; i < 40 * 60; i++) {
        panel_px[i] = 0xff00ff00u;
    }
    for (int i = 0; i < 80 * 50; i++) {
        win_px[i] = 0xffff0000u;
    }
    s.panel = &panel, s.panel_at = (struct canvas_rect){260, 20, 40, 60};
    uint32_t id = scene_open_on(&s, (struct canvas_rect){230, 30, 80, 50}, (struct canvas){win_px, 80, 50, 80}, true);
    scene_set_bare(&s, id);
    scene_set_panel_under(&s, true);
    compose();
    CHECK(back_px[50 * W + 280] == 0xffff0000u); /* the window, over the panel */
    CHECK(back_px[25 * W + 280] == 0xff00ff00u); /* the panel where no window is */
    scene_set_panel_under(&s, false);
    compose();
    CHECK(back_px[50 * W + 280] == 0xff00ff00u); /* the panel, over the window */
    CHECK(back_px[50 * W + 240] == 0xffff0000u);
    scene_close(&s, id);
    s.panel = NULL;
}

/* A window lowered goes under every other; the bottom one and an unknown
 * one change nothing. */
static void test_a_window_is_lowered(void) {
    uint32_t a, b, c3;
    fresh();
    a = scene_open(&s, (struct canvas_rect){10, 10, 60, 40});
    b = scene_open(&s, (struct canvas_rect){20, 20, 60, 40});
    c3 = scene_open(&s, (struct canvas_rect){30, 30, 60, 40});
    scene_lower(&s, c3);
    CHECK(s.window[s.order[0]].id == c3 && s.window[s.order[1]].id == a && s.window[s.order[2]].id == b);
    scene_lower(&s, c3);
    scene_lower(&s, 9999);
    CHECK(s.window[s.order[0]].id == c3 && s.window[s.order[2]].id == b && s.windows == 3);
    CHECK(scene_zoom_area(&s).w == W && scene_zoom_area(&s).h == H && scene_zoom_area(&s).x == 0);
}

/* A little damage inside a window's opaque middle is plain; the same at its edge, on the desktop, or a lot of it, is not. */
static void test_a_small_change_inside_a_window_is_plain(void) {
    uint32_t id;
    fresh();
    id = scene_open(&s, (struct canvas_rect){40, 30, 200, 140});
    (void)compose(); /* its glass is made: opaque in its middle */
    CHECK(!scene_small_and_plain(&s, 10000)); /* nothing damaged */
    scene_window_changed(&s, id, (struct canvas_rect){50, 60, 40, 20});
    CHECK(scene_small_and_plain(&s, 10000));
    CHECK(!scene_small_and_plain(&s, 100)); /* too many pixels */
    scene_window_changed(&s, id, (struct canvas_rect){0, 0, 20, 8});
    CHECK(!scene_small_and_plain(&s, 10000)); /* its corner: the outline's */
    (void)compose();
    scene_damage(&s, (struct canvas_rect){0, 0, 10, 10});
    CHECK(!scene_small_and_plain(&s, 10000)); /* the bare desktop */
    (void)compose();
}

int main(void) {
    RUN(test_a_small_change_inside_a_window_is_plain);
    RUN(test_a_window_is_lowered);
    RUN(test_the_panel_under_or_over_the_windows);
    RUN(test_a_programs_surface_is_rounded_at_the_foot);
    RUN(test_a_shown_picture_is_copied_not_blended);
    RUN(test_the_wallpaper_alone);
    RUN(test_a_window_with_its_shadow);
    RUN(test_moving_restores_what_was_under);
    RUN(test_order_and_raising);
    RUN(test_glass_lenses_what_is_below);
    RUN(test_damage_is_merged_and_bounded);
    RUN(test_bad_windows_are_refused);
    RUN(test_a_change_inside_a_window);
    RUN(test_glass_follows_only_what_is_below);
    RUN(test_a_glass_reads_what_was_said_below);
    RUN(test_a_hidden_window);
    RUN(test_a_tabbed_window_is_veiled_and_shaped);
    RUN(test_a_bare_window_is_only_its_pixels);
    scene_close_all(&s);
    return check_failures != 0;
}
