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
    clients_init(&c, control, surfaces, &s, NULL, (struct clients_ports){.alive = alive});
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
        {8, 2048, 2048, 0, 2048},                         /* 16 MiB: past the area */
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

/* A connection's states: one just claimed (its owner's pid not written yet)
 * is left alone, whatever the liveness check would say of pid 0; one whose
 * program said goodbye is closed and freed, its pid cleared before it is
 * free, so the next owner is never judged by this one's pid. */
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
    RUN(test_claiming_and_leaving);
    RUN(test_a_resizable_window_is_zoomed_and_put_back);
    free(control), free(surface0);
    scene_close_all(&s);
    return check_failures != 0;
}
