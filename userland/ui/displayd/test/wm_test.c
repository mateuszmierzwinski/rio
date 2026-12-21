#include "wm.h"

#include "chrome.h"
#include "check.h"

#define W 400
#define H 300

static uint32_t back_px[W * H], paper_px[W * H];
static struct scene s;
static uint32_t button_window;

static uint32_t a_button(void *ctx, int32_t x, int32_t y) {
    (void)ctx;
    return x < 20 && y > H - 20 ? button_window : 0u;
}

static struct wm fresh(uint32_t *a, uint32_t *b) {
    for (int i = 0; i < W * H; i++) {
        paper_px[i] = 0xff000000u;
    }
    scene_init(&s, (struct canvas){back_px, W, H, W}, &(struct canvas){paper_px, W, H, W});
    *a = scene_open(&s, (struct canvas_rect){50, 50, 120, 100});
    *b = scene_open(&s, (struct canvas_rect){100, 80, 120, 100});
    return (struct wm){.panel_button_at = a_button};
}

static uint32_t top(void) {
    return s.window[s.order[s.windows - 1u]].id;
}

static void test_the_window_under_the_pointer(void) {
    uint32_t a, b;
    fresh(&a, &b);
    CHECK(wm_window_at(&s, 60, 60) == a && wm_window_at(&s, 150, 120) == b && wm_window_at(&s, 5, 5) == 0);
}

/* A press in a window's content raises and focuses it, and does not drag. */
static void test_a_click_raises_and_focuses(void) {
    uint32_t a, b;
    struct wm w = fresh(&a, &b);
    wm_pointer(&w, &s, 60, 120, 1u);
    CHECK(top() == a && w.focus == a && w.dragging == 0);
    wm_pointer(&w, &s, 90, 140, 1u); /* moving with it held: content is not a handle */
    CHECK(s.window[s.order[s.windows - 1u]].at.x == 50);
    wm_pointer(&w, &s, 90, 140, 0u);
    wm_pointer(&w, &s, 5, 5, 1u); /* the desktop: nothing has the keys */
    CHECK(w.focus == 0);
}

/* A press on a title bar drags the window by where it was held. */
static void test_a_title_bar_drags(void) {
    uint32_t a, b;
    struct wm w = fresh(&a, &b);
    wm_pointer(&w, &s, 110, 85, 1u); /* b's title bar */
    CHECK(w.dragging == b && w.focus == b);
    wm_pointer(&w, &s, 210, 185, 1u);
    CHECK(s.window[s.order[s.windows - 1u]].at.x == 200 && s.window[s.order[s.windows - 1u]].at.y == 180);
    wm_pointer(&w, &s, 210, 185, 0u);
    CHECK(w.dragging == 0);
    wm_pointer(&w, &s, 300, 250, 0u); /* released: moving does not drag */
    CHECK(s.window[s.order[s.windows - 1u]].at.x == 200);
}

static void test_a_panel_button_raises_its_window(void) {
    uint32_t a, b;
    struct wm w = fresh(&a, &b);
    button_window = a;
    wm_pointer(&w, &s, 10, H - 10, 1u);
    CHECK(top() == a && w.focus == a && w.dragging == 0);
}

/* Coordinates from a viewer are clamped to the screen. */
static void test_the_pointer_stays_on_the_screen(void) {
    uint32_t a, b;
    struct wm w = fresh(&a, &b);
    wm_pointer(&w, &s, -500, 100000, 0u);
    CHECK(w.x == 0 && w.y == H - 1);
}

int main(void) {
    RUN(test_the_window_under_the_pointer);
    RUN(test_a_click_raises_and_focuses);
    RUN(test_a_title_bar_drags);
    RUN(test_a_panel_button_raises_its_window);
    RUN(test_the_pointer_stays_on_the_screen);
    return check_failures != 0;
}
