#include "clients.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define W 640
#define H 480

static uint32_t back_px[W * H], paper_px[W * H];
static struct scene s;
static struct window_control *control;
static uint32_t *surface0;
static struct clients c;
static bool is_alive = true;

static bool alive(uint32_t pid) {
    (void)pid;
    return is_alive;
}

static uint32_t freshened, fresh_offset, fresh_bytes;

static void made_fresh(uint32_t slot, uint32_t offset, uint32_t bytes) {
    (void)slot;
    freshened++, fresh_offset = offset, fresh_bytes = bytes;
}

static void fresh(void) {
    uint32_t *surfaces[WINDOW_SLOTS] = {surface0, NULL, NULL, NULL};
    for (int i = 0; i < W * H; i++) {
        paper_px[i] = 0xff000000u;
    }
    scene_close_all(&s);
    scene_init(&s, (struct canvas){back_px, W, H, W}, &(struct canvas){paper_px, W, H, W});
    memset(control, 0, sizeof *control);
    control->slot[0].state = SLOT_TAKEN, control->slot[0].pid = 42;
    is_alive = true;
    clients_init(&c, control, surfaces, &s, NULL, (struct clients_ports){.alive = alive, .fresh = made_fresh});
}

static void request(struct window_request r) {
    struct window_slot *sl = &control->slot[0];
    uint32_t n = atomic_load(&sl->requests_written);
    sl->request[n % WINDOW_RING] = r;
    atomic_store(&sl->requests_written, n + 1u);
}

static struct window_event last_event(void) {
    struct window_slot *sl = &control->slot[0];
    return sl->event[(atomic_load(&sl->events_written) - 1u) % WINDOW_RING];
}

static struct window_request create_of(uint32_t handle, int32_t w, int32_t h, uint32_t offset, uint32_t stride) {
    return (struct window_request){.kind = REQ_CREATE, .handle = handle, .w = w, .h = h, .offset = offset,
                                   .stride = stride, .title = "Hello"};
}

static void test_a_window_is_made_from_the_programs_pixels(void) {
    uint32_t slot, handle;
    fresh();
    request(create_of(7, 200, 120, 4096, 200));
    clients_poll(&c);
    CHECK(s.windows == 1 && last_event().kind == EV_CREATED && last_event().ok == 1);
    CHECK(clients_owner(&c, s.window[s.order[0]].id, &slot, &handle) && slot == 0 && handle == 7);
    CHECK(s.window[s.order[0]].surface.px == surface0 + 4096 / 4);
    CHECK(s.window[s.order[0]].frame.px != NULL && s.window[s.order[0]].external);
}

/* A create that is not wholly the program's, or makes no sense, is refused. */
static void test_hostile_creates_are_refused(void) {
    static const struct { uint32_t handle; int32_t w, h; uint32_t offset, stride; } bad[] = {
        {1, 100, 100, WINDOW_SURFACE_BYTES - 1000u, 100}, /* runs past the area */
        {2, 100, 100, 0, 50},                             /* stride narrower than the window */
        {3, 0, 100, 0, 100}, {4, 100, -1, 0, 100},       /* no size */
        {5, 4000, 10, 0, 4000},                           /* past the side limit */
        {6, 100, 100, 2, 100},                            /* unaligned */
        {0, 100, 100, 0, 100},                            /* no handle */
        {8, 2048, 2048, WINDOW_SURFACE_BYTES / 2u + 4096u, 2048}, /* 16 MiB from past the middle: past the area */
    };
    fresh();
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        request(create_of(bad[i].handle, bad[i].w, bad[i].h, bad[i].offset, bad[i].stride));
        clients_poll(&c);
        CHECK(last_event().kind == EV_CREATED && last_event().ok == 0);
    }
    CHECK(s.windows == 0);
    request(create_of(9, 10, 10, 0, 10));
    request(create_of(9, 10, 10, 4096, 10)); /* a handle used twice */
    clients_poll(&c);
    CHECK(s.windows == 1 && last_event().ok == 0);
}

static void test_requests_on_its_own_windows_only(void) {
    struct window_request t = {.kind = REQ_TITLE, .handle = 7};
    fresh();
    request(create_of(7, 200, 120, 0, 200));
    clients_poll(&c);
    memset(t.title, 'x', sizeof t.title); /* no terminator: cut at its room */
    request(t);
    request((struct window_request){.kind = REQ_DAMAGE, .handle = 99, .w = 5, .h = 5}); /* not its window */
    clients_poll(&c);
    CHECK(strlen(c.client[0].win[0].title) == WINDOW_TITLE_MAX - 1u);
    request((struct window_request){.kind = REQ_CLOSE, .handle = 7});
    clients_poll(&c);
    CHECK(s.windows == 0 && c.client[0].win[0].handle == 0);
}

/* Counters run far ahead: at most a ring's worth is read. */
static void test_a_runaway_writer_is_bounded(void) {
    fresh();
    atomic_store(&control->slot[0].requests_written, 1000000u);
    clients_poll(&c);
    CHECK(atomic_load(&control->slot[0].requests_read) == 1000000u && s.windows == 0);
}

static void test_a_dead_programs_windows_are_closed(void) {
    fresh();
    request(create_of(7, 200, 120, 0, 200));
    clients_poll(&c);
    is_alive = false;
    clients_poll(&c);
    CHECK(s.windows == 0 && atomic_load(&control->slot[0].state) == SLOT_FREE);
}

static void test_input_reaches_the_window(void) {
    struct canvas_rect at;
    uint32_t id;
    fresh();
    request(create_of(7, 200, 120, 0, 200));
    clients_poll(&c);
    id = s.window[s.order[0]].id;
    CHECK(scene_place(&s, id, &at) == 0);
    clients_pointer(&c, id, at.x + 50, at.y + 60, 1u);
    CHECK(last_event().kind == EV_POINTER && last_event().x == 50 && last_event().y == 60);
    clients_pointer(&c, id, at.x + 18, at.y + 18, 1u);
    CHECK(last_event().kind == EV_CLOSE && last_event().handle == 7);
    clients_key(&c, id, 'q', true);
    CHECK(last_event().kind == EV_KEY && last_event().keysym == 'q' && last_event().down == 1);
    for (int i = 0; i < 100; i++) {
        clients_key(&c, id, 'z', true); /* the program is not reading: dropped, not waited for */
    }
    CHECK(atomic_load(&control->slot[0].events_written) - atomic_load(&control->slot[0].events_read) == WINDOW_RING);
}

/* A program resizes its own window; a resize that is not wholly its own is refused. */
static void test_a_window_is_resized(void) {
    struct window_request r = create_of(7, 300, 200, 0, 300);
    fresh();
    request(r);
    clients_poll(&c);
    r.kind = REQ_RESIZE, r.w = 400, r.h = 260, r.offset = 1u << 20, r.stride = 400;
    request(r);
    clients_poll(&c);
    CHECK(last_event().kind == EV_RESIZED && last_event().ok == 1);
    CHECK(s.window[s.order[0]].at.w == 400 && s.window[s.order[0]].surface.px == surface0 + (1u << 20) / 4u);
    r.offset = WINDOW_SURFACE_BYTES - 100u;
    request(r);
    r.handle = 99, r.offset = 0;
    request(r);
    clients_poll(&c);
    CHECK(last_event().kind == EV_RESIZED && last_event().ok == 0 && s.window[s.order[0]].at.w == 400);
}

static uint32_t events_sent(void) {
    return atomic_load(&control->slot[0].events_written);
}

/* A shown picture is answered once, as it is taken (its program may then draw into the picture it
 * showed before); one that cannot be taken is answered too, as nothing will be composed for it. */
static void test_a_shown_picture_is_answered_as_it_is_taken(void) {
    struct window_request r = create_of(7, 300, 200, 0, 300);
    uint32_t before;
    fresh();
    request(r);
    clients_poll(&c);
    r.kind = REQ_SHOW, r.offset = 1u << 20;
    request(r);
    before = events_sent();
    clients_poll(&c);
    CHECK(events_sent() == before + 1u && last_event().kind == EV_SHOWN && last_event().handle == 7);
    clients_poll(&c);
    CHECK(events_sent() == before + 1u);
    r.offset = WINDOW_SURFACE_BYTES - 100u;
    request(r);
    clients_poll(&c);
    CHECK(events_sent() == before + 2u && last_event().kind == EV_SHOWN);
}

/* A list written into the surface at `offset`: a header that claims `items` and `words`, then one sound item. */
static void write_said(uint32_t offset, uint32_t items, uint32_t words) {
    struct window_said claimed = {items, words};
    struct canvas_item fill = {.kind = CANVAS_ITEM_FILL, .rect = {0, 0, 300, 200}, .color = 0xfff0f0f4u};
    memcpy((uint8_t *)surface0 + offset, &claimed, sizeof claimed);
    memcpy((uint8_t *)surface0 + offset + sizeof claimed, &fill, sizeof fill);
}

static const struct canvas_list *said_of_the_window(void) {
    return s.window[s.order[0]].said;
}

/* A window's content said as a list: copied out of the program's memory when the request is taken, so
 * that what the program writes there afterwards changes nothing; forgotten at a new size and at its end. */
static void test_a_said_list_is_copied_and_kept(void) {
    struct window_request r = create_of(7, 300, 200, 0, 300);
    uint32_t at = WINDOW_SURFACE_BYTES - WINDOW_SAID_BYTES;
    fresh();
    request(r);
    clients_poll(&c);
    CHECK(said_of_the_window() == NULL);
    write_said(at, 1, 0);
    request((struct window_request){.kind = REQ_SAY, .handle = 7, .offset = at});
    clients_poll(&c);
    CHECK(said_of_the_window() != NULL && said_of_the_window()->count == 1);
    CHECK(said_of_the_window()->items[0].kind == CANVAS_ITEM_FILL && said_of_the_window()->items[0].rect.w == 300);
    CHECK((const uint8_t *)said_of_the_window()->items < (const uint8_t *)surface0 ||
          (const uint8_t *)said_of_the_window()->items >= (const uint8_t *)surface0 + WINDOW_SURFACE_BYTES);
    memset((uint8_t *)surface0 + at, 0xff, 256); /* the program scribbles over it */
    CHECK(said_of_the_window()->count == 1 && said_of_the_window()->items[0].rect.w == 300);
    CHECK(!s.window[s.order[0]].unpainted);
    write_said(at, 1, 0);
    request((struct window_request){.kind = REQ_SAY, .handle = 7, .offset = at, .x = 1}); /* said only: no pixels drawn */
    clients_poll(&c);
    CHECK(said_of_the_window() != NULL && s.window[s.order[0]].unpainted);
    r.kind = REQ_RESIZE, r.w = 320, r.stride = 320, r.offset = 1u << 20;
    request(r);
    clients_poll(&c);
    CHECK(said_of_the_window() == NULL && !s.window[s.order[0]].unpainted); /* said for the size it had */
}

/* A list that does not lie in the surface, or claims more than a list may hold, is not taken: the
 * window keeps its pixels, and nothing outside the surface is read. A pop-up never says. */
static void test_hostile_sayings_are_refused(void) {
    static const struct { uint32_t offset, items, words; } bad[] = {
        {WINDOW_SURFACE_BYTES - 4u, 1, 0},                      /* its header runs past the area */
        {WINDOW_SURFACE_BYTES, 1, 0},                           /* past the area altogether */
        {0xfffffff0u, 1, 0},
        {4098, 1, 0},                                           /* not on a word */
        {WINDOW_SURFACE_BYTES - 64u, 1, 0},                     /* its item runs past the area */
        {1u << 20, WINDOW_SAID_ITEMS + 1u, 0},                  /* more items than a list holds */
        {1u << 20, 0xffffffffu, 0},
        {1u << 20, 1, WINDOW_SAID_WORDS + 1u},                  /* more words */
        {1u << 20, 1, 0xffffffffu},
        {WINDOW_SURFACE_BYTES - 4096u, 40, WINDOW_SAID_WORDS},  /* each within its limit, together past the area */
    };
    fresh();
    request(create_of(7, 300, 200, 0, 300));
    clients_poll(&c);
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct window_said claimed = {bad[i].items, bad[i].words};
        if ((uint64_t)bad[i].offset + sizeof claimed <= WINDOW_SURFACE_BYTES) {
            memcpy((uint8_t *)surface0 + bad[i].offset, &claimed, sizeof claimed); /* what it claims, where it lies in the area */
        }
        request((struct window_request){.kind = REQ_SAY, .handle = 7, .offset = bad[i].offset});
        clients_poll(&c);
        CHECK(said_of_the_window() == NULL);
    }
    write_said(1u << 20, 1, 0);
    request((struct window_request){.kind = REQ_SAY, .handle = 99, .offset = 1u << 20}); /* nobody's window */
    clients_poll(&c);
    CHECK(said_of_the_window() == NULL);
}

/* A window that grows past the screen's foot or side is moved back onto it; one that still fits stays. */
static void test_a_grown_window_stays_on_the_screen(void) {
    struct window_request r = create_of(7, 200, 100, 0, 200);
    struct canvas_rect at;
    uint32_t id;
    fresh();
    request(r);
    clients_poll(&c);
    id = s.window[s.order[0]].id;
    scene_move(&s, id, s.back.width - 260, s.back.height - 150);
    r.kind = REQ_RESIZE, r.w = 240, r.h = 120, r.offset = 1u << 20, r.stride = 240;
    request(r);
    clients_poll(&c);
    CHECK(scene_place(&s, id, &at) == 0 && at.x == s.back.width - 260 && at.y == s.back.height - 150); /* it fits: not moved */
    r.w = 400, r.h = 300, r.offset = 2u << 20, r.stride = 400;
    request(r);
    clients_poll(&c);
    CHECK(scene_place(&s, id, &at) == 0 && at.x + at.w == s.back.width && at.y + at.h == s.back.height);
}

/* A connection's states: one just claimed (its owner's pid not written yet)
 * is left alone, whatever the liveness check would say of pid 0; one whose
 * program said goodbye is closed and freed, its pid cleared before it is
 * free, so the next owner is never judged by this one's pid. */
static struct window_request tab_of(int32_t index, int32_t state, const char *label) {
    struct window_request r = {.kind = REQ_TAB, .handle = 7, .x = index, .y = state, .w = 0x12c0392b};
    memset(r.title, 'x', sizeof r.title); /* no end: the server must cut it */
    memcpy(r.title, label, strlen(label) + (strlen(label) < 8 ? 1 : 0));
    return r;
}

static void test_small_tabs_are_set_and_pressed(void) {
    const struct client_window *w = &c.client[0].win[0];
    struct canvas_rect at;
    int32_t from;
    fresh();
    request(create_of(7, 400, 120, 0, 400));
    request(tab_of(0, TAB_ACTIVE, "one"));
    request(tab_of(1, TAB_SHOWN, "a-name-with-no-end-at-all"));
    clients_poll(&c);
    CHECK(w->tabs.tab[0].shown && w->tabs.tab[0].active && strcmp(w->tabs.tab[0].label, "one") == 0);
    CHECK(w->tabs.tab[0].colour == 0xc0392bu); /* the colour's top byte is not kept */
    CHECK(w->tabs.tab[1].shown && !w->tabs.tab[1].active && strlen(w->tabs.tab[1].label) == WINDOW_TAB_LABEL - 1u);
    request(tab_of(1, TAB_ACTIVE, "two"));
    clients_poll(&c);
    CHECK(w->tabs.tab[1].active && !w->tabs.tab[0].active);
    CHECK(scene_place(&s, w->scene_id, &at) == 0);
    from = chrome_small_tabs_from(NULL, w->title, at.w, false);
    CHECK(clients_tab_pressed(&c, w->scene_id, at.x + from + 70, at.y + 10));
    CHECK(last_event().kind == EV_TAB && last_event().handle == 7 && last_event().x == 1);
    CHECK(clients_tab_pressed(&c, w->scene_id, at.x + from + 130, at.y + 10) && last_event().x == (int32_t)WINDOW_TAB_NEW);
    CHECK(!clients_tab_pressed(&c, w->scene_id, at.x + 20, at.y + 10)); /* the window's own tab */
    CHECK(!clients_tab_pressed(&c, w->scene_id, at.x + from + 10, at.y + 60)); /* the body */
    request(tab_of(0, TAB_GONE, ""));
    request(tab_of(1, TAB_GONE, ""));
    clients_poll(&c);
    CHECK(!clients_tab_pressed(&c, w->scene_id, at.x + from + 10, at.y + 10)); /* no tabs, no "+" */
}

static void test_hostile_tabs_are_refused(void) {
    const struct client_window *w = &c.client[0].win[0];
    struct chrome_tabs before;
    fresh();
    request(create_of(7, 120, 120, 0, 120));
    clients_poll(&c);
    before = w->tabs;
    request(tab_of(-1, TAB_ACTIVE, "x"));
    request(tab_of((int32_t)WINDOW_TABS, TAB_ACTIVE, "x"));
    request(tab_of(0x7fffffff, TAB_SHOWN, "x"));
    request(tab_of(0, 3, "x"));
    request(tab_of(0, -1, "x"));
    request((struct window_request){.kind = REQ_TAB, .handle = 99, .x = 0, .y = TAB_ACTIVE}); /* nobody's window */
    clients_poll(&c);
    CHECK(memcmp(&before, &w->tabs, sizeof before) == 0);
    for (int32_t i = 0; i < (int32_t)WINDOW_TABS; i++) { /* more tabs than a narrow window holds */
        request(tab_of(i, TAB_SHOWN, "wide"));
    }
    clients_poll(&c);
    CHECK(!clients_tab_pressed(&c, w->scene_id, s.window[s.order[0]].at.x + 119, s.window[s.order[0]].at.y + 10));
    CHECK(s.window[s.order[0]].tab.width <= 120 - CHROME_TAB_FLARE);
}

/* A tab that asked for a close box has one at its end while it is the active
 * one: a press there says so (y 1), a press on the rest of it does not, and
 * a tab that did not ask has none. */
static void test_a_small_tabs_close_box(void) {
    const struct client_window *w = &c.client[0].win[0];
    struct window_request closable = tab_of(1, TAB_ACTIVE, "two");
    struct canvas_rect at;
    int32_t from, first = -1, last = -1;
    fresh();
    closable.h = 1;
    request(create_of(7, 400, 120, 0, 400));
    request(tab_of(0, TAB_SHOWN, "one"));
    request(closable);
    clients_poll(&c);
    CHECK(w->tabs.tab[1].closable && !w->tabs.tab[0].closable && scene_place(&s, w->scene_id, &at) == 0);
    from = chrome_small_tabs_from(NULL, w->title, at.w, false);
    for (int32_t x = from; x < from + 200; x++) { /* where tab 1 begins and ends */
        if (clients_tab_pressed(&c, w->scene_id, at.x + x, at.y + 10) && last_event().x == 1) {
            first = first < 0 ? x : first;
            last = x;
        }
        atomic_store(&control->slot[0].events_read, atomic_load(&control->slot[0].events_written)); /* read, as a program would */
    }
    CHECK(first > from && last > first + 20);
    CHECK(clients_tab_pressed(&c, w->scene_id, at.x + first + 2, at.y + 10) && last_event().x == 1 && last_event().y == 0);
    CHECK(clients_tab_pressed(&c, w->scene_id, at.x + last - 2, at.y + 10) && last_event().x == 1 && last_event().y == 1);
    CHECK(clients_tab_pressed(&c, w->scene_id, at.x + from + 2, at.y + 10) && last_event().x == 0 && last_event().y == 0);
}

/* The pointer's shape is the window's over its content, the arrow over its
 * tab row, over what is no program's window and for a shape there is none
 * of. */
static void test_a_windows_pointer_shape(void) {
    const struct client_window *w = &c.client[0].win[0];
    struct window_request shape = {.kind = REQ_CURSOR, .handle = 7, .x = POINTER_TEXT};
    struct canvas_rect at;
    fresh();
    request(create_of(7, 400, 120, 0, 400));
    clients_poll(&c);
    CHECK(scene_place(&s, w->scene_id, &at) == 0);
    CHECK(clients_pointer_shape(&c, w->scene_id, at.y + 60) == POINTER_ARROW); /* nothing asked yet */
    CHECK(clients_damages_of(&c, w->scene_id) == 0 && clients_damages_of(&c, w->scene_id + 1000u) == 0);
    request((struct window_request){.kind = REQ_DAMAGE, .handle = 7, .x = 0, .y = 0, .w = 10, .h = 10});
    clients_poll(&c);
    CHECK(clients_damages_of(&c, w->scene_id) == 1); /* its program drew: who times a key sees it */
    /* The picture at another place, drawn by the GPU: made fresh, then shown. */
    freshened = 0;
    request((struct window_request){.kind = REQ_SHOW, .handle = 7, .w = 400, .h = 120, .offset = 4096u * 50u, .stride = 400,
                                     .reserved = {0, 0, 1}});
    clients_poll(&c);
    CHECK(freshened == 1 && fresh_offset == 4096u * 50u && fresh_bytes == 400u * 120u * 4u); /* the first: all rows */
    /* A part changed: its rows and the rows of the show before are made fresh. */
    request((struct window_request){.kind = REQ_SHOW, .handle = 7, .x = 10, .y = 40, .w = 400, .h = 120, .offset = 0, .stride = 400,
                                     .reserved = {100, 20, 1}});
    clients_poll(&c);
    CHECK(freshened == 2 && fresh_offset == 0 && fresh_bytes == 400u * 120u * 4u); /* the show before was all of it */
    request((struct window_request){.kind = REQ_SHOW, .handle = 7, .x = 10, .y = 70, .w = 400, .h = 120, .offset = 4096u * 50u,
                                     .stride = 400, .reserved = {100, 20, 1}});
    clients_poll(&c);
    CHECK(freshened == 3 && fresh_offset == 4096u * 50u + 40u * 400u * 4u && fresh_bytes == 50u * 400u * 4u); /* rows 40 to 90 */
    CHECK(scene_surface(&s, w->scene_id)->px == surface0 + 4096u * 50u / 4u && clients_damages_of(&c, w->scene_id) == 4);
    request((struct window_request){.kind = REQ_SHOW, .handle = 7, .w = 401, .h = 120, .offset = 0, .stride = 401});
    clients_poll(&c); /* another size than the window's: nothing changes */
    CHECK(scene_surface(&s, w->scene_id)->px == surface0 + 4096u * 50u / 4u && clients_damages_of(&c, w->scene_id) == 4);
    request(shape);
    clients_poll(&c);
    CHECK(clients_pointer_shape(&c, w->scene_id, at.y + 60) == POINTER_TEXT);
    CHECK(clients_pointer_shape(&c, w->scene_id, at.y + 10) == POINTER_ARROW); /* its tab row */
    CHECK(clients_pointer_shape(&c, w->scene_id + 1000u, at.y + 60) == POINTER_ARROW);
    shape.x = 77;
    request(shape);
    clients_poll(&c);
    CHECK(clients_pointer_shape(&c, w->scene_id, at.y + 60) == POINTER_ARROW);
}

static struct window_request popup_of(uint32_t handle, uint32_t of, int32_t x, int32_t y, uint32_t offset) {
    return (struct window_request){.kind = REQ_POPUP, .handle = handle, .x = x, .y = y, .w = 80, .h = 60,
                                   .offset = offset, .stride = 80, .reserved = {of}};
}

/* A pop-up is a bare window where its program says from its own window's
 * top left, on top; keys meant for it go to that window; it is no task of
 * the panel's, and has no close box or tabs to press. */
/* A window's owner is known by its number, and any program may ask for a window to be brought
 * to the front (a task manager's list and its "Switch To"). */
static void test_a_window_has_an_owner_and_can_be_brought_forward(void) {
    uint32_t first, second;
    fresh();
    request(create_of(7, 200, 120, 4096, 200));
    request(create_of(8, 200, 120, 1u << 20, 200));
    clients_poll(&c);
    first = s.window[s.order[0]].id, second = s.window[s.order[1]].id;
    CHECK(s.windows == 2 && clients_pid(&c, first) == 42 && clients_pid(&c, second) == 42);
    CHECK(clients_pid(&c, 0) == 0 && clients_pid(&c, first + second + 100u) == 0);
    request((struct window_request){.kind = REQ_ACTIVATE, .x = (int32_t)first});
    clients_poll(&c);
    CHECK(s.window[s.order[1]].id == first); /* on top now */
    request((struct window_request){.kind = REQ_ACTIVATE, .x = 9999}); /* nobody's: nothing happens */
    request((struct window_request){.kind = REQ_ACTIVATE, .x = -3});
    clients_poll(&c);
    CHECK(s.windows == 2 && s.window[s.order[1]].id == first);
}

static void test_a_popup_of_a_window(void) {
    struct canvas_rect of, at;
    struct panel_state tasks = {0};
    uint32_t popup;
    fresh();
    request(create_of(7, 200, 120, 4096, 200));
    clients_poll(&c);
    CHECK(scene_place(&s, s.window[s.order[0]].id, &of) == 0);
    request(popup_of(8, 7, 30, 50, 1u << 20));
    clients_poll(&c);
    popup = s.window[s.order[s.windows - 1]].id;
    CHECK(s.windows == 2 && last_event().kind == EV_CREATED && last_event().handle == 8 && last_event().ok == 1);
    CHECK(scene_place(&s, popup, &at) == 0 && at.x == of.x + 30 && at.y == of.y + 50 && at.w == 80 && at.h == 60);
    CHECK(s.window[s.order[s.windows - 1]].bare);
    clients_key(&c, popup, 'a', true);
    CHECK(last_event().kind == EV_KEY && last_event().handle == 7);
    CHECK(!clients_on_close(&c, popup, at.x + 8, at.y + 8) && !clients_tab_pressed(&c, popup, at.x + 40, at.y + 8));
    clients_tasks(&c, &tasks, 0);
    CHECK(tasks.tasks == 1);
    request((struct window_request){.kind = REQ_CLOSE, .handle = 8});
    clients_poll(&c);
    CHECK(s.windows == 1);
}

/* A pop-up of a window that is not the program's, of another pop-up, with a
 * handle in use or with pixels outside the program's area is refused. */
static void test_hostile_popups_are_refused(void) {
    fresh();
    request(create_of(7, 200, 120, 4096, 200));
    request(popup_of(8, 99, 0, 0, 1u << 20)); /* no such window */
    request(popup_of(7, 7, 0, 0, 1u << 20));  /* the handle is its window's */
    request(popup_of(9, 7, 0, 0, WINDOW_SURFACE_BYTES - 64u)); /* past the area */
    clients_poll(&c);
    CHECK(s.windows == 1 && last_event().kind == EV_CREATED && last_event().ok == 0);
    request(popup_of(8, 7, 0, 0, 1u << 20));
    request(popup_of(10, 8, 0, 0, 2u << 20)); /* a pop-up of a pop-up */
    clients_poll(&c);
    CHECK(s.windows == 2 && last_event().handle == 10 && last_event().ok == 0);
}

static void test_claiming_and_leaving(void) {
    fresh();
    request(create_of(1, 100, 80, 0, 100));
    clients_poll(&c);
    CHECK(s.windows == 1);
    control->slot[1].state = SLOT_TAKEN, control->slot[1].pid = 0; /* claimed this instant */
    is_alive = false;
    control->slot[0].pid = 0; /* and so is this one, as far as its pid says */
    clients_poll(&c);
    CHECK(atomic_load(&control->slot[1].state) == SLOT_TAKEN && atomic_load(&control->slot[0].state) == SLOT_TAKEN);
    CHECK(s.windows == 1);
    is_alive = true;
    control->slot[0].pid = 42;
    atomic_store(&control->slot[0].state, SLOT_LEAVING); /* goodbye */
    clients_poll(&c);
    CHECK(atomic_load(&control->slot[0].state) == SLOT_FREE && control->slot[0].pid == 0 && s.windows == 0);
}

/* Zooming: only a window its program resizes; it is moved at once and its
 * program asked for the size; put back, it returns to where and as large as
 * it was. The zoom box is on such a window's tab alone. */
static void test_a_resizable_window_is_zoomed_and_put_back(void) {
    struct canvas_rect area = {0, 0, W, H}, at, before;
    struct window_event ev;
    uint32_t id;
    fresh();
    request(create_of(1, 100, 80, 0, 100));
    clients_poll(&c);
    id = s.window[s.order[0]].id;
    scene_place(&s, id, &before);
    CHECK(!clients_zoom(&c, id, true, area) && !clients_zoomed(&c, id)); /* its program never said it resizes */
    CHECK(!clients_on_zoom(&c, id, before.x + s.window[s.order[0]].tab.width - 10, before.y + 12));
    request((struct window_request){.kind = REQ_RESIZABLE, .handle = 1});
    clients_poll(&c);
    CHECK(clients_zoom(&c, id, true, area) && clients_zoomed(&c, id));
    ev = last_event();
    scene_place(&s, id, &at);
    CHECK(ev.kind == EV_CONFIGURE && ev.handle == 1 && ev.x == W && ev.y == H && at.x == 0 && at.y == 0);
    CHECK(clients_zoom(&c, id, true, area)); /* again: nothing more, still true */
    CHECK(clients_zoom(&c, id, false, area) && !clients_zoomed(&c, id));
    ev = last_event();
    scene_place(&s, id, &at);
    CHECK(ev.kind == EV_CONFIGURE && ev.x == before.w && ev.y == before.h && at.x == before.x && at.y == before.y);
    CHECK(!clients_zoom(&c, 9999, true, area) && !clients_zoomed(&c, 9999) && !clients_on_zoom(&c, 9999, 5, 5));
}

int main(void) {
    control = calloc(1, sizeof *control);
    surface0 = calloc(1, WINDOW_SURFACE_BYTES);
    RUN(test_a_window_is_made_from_the_programs_pixels);
    RUN(test_hostile_creates_are_refused);
    RUN(test_requests_on_its_own_windows_only);
    RUN(test_a_runaway_writer_is_bounded);
    RUN(test_a_dead_programs_windows_are_closed);
    RUN(test_input_reaches_the_window);
    RUN(test_a_window_is_resized);
    RUN(test_a_shown_picture_is_answered_as_it_is_taken);
    RUN(test_a_said_list_is_copied_and_kept);
    RUN(test_hostile_sayings_are_refused);
    RUN(test_a_grown_window_stays_on_the_screen);
    RUN(test_small_tabs_are_set_and_pressed);
    RUN(test_hostile_tabs_are_refused);
    RUN(test_a_small_tabs_close_box);
    RUN(test_a_windows_pointer_shape);
    RUN(test_a_window_has_an_owner_and_can_be_brought_forward);
    RUN(test_a_popup_of_a_window);
    RUN(test_hostile_popups_are_refused);
    RUN(test_claiming_and_leaving);
    RUN(test_a_resizable_window_is_zoomed_and_put_back);
    free(control), free(surface0);
    scene_close_all(&s);
    return check_failures != 0;
}
