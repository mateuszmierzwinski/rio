#include "clients.h"

#include "launch.h"

#include <stdlib.h>
#include <string.h>

#include "chrome.h"
#include "rects.h"

#define CASCADE 32
#define FIRST_X 160
#define FIRST_Y 80

void clients_init(struct clients *c, struct window_control *control, uint32_t *const surfaces[WINDOW_SLOTS],
                  struct scene *scene, const struct canvas_font *font, struct clients_ports ports) {
    memset(c, 0, sizeof *c);
    c->control = control, c->scene = scene, c->font = font, c->ports = ports;
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        c->client[i].surface = surfaces[i];
    }
}

/* ── events to a program ──────────────────────────────────────────────────── */

/* One event into connection i's ring, dropped when the program has not kept
 * up: displayd never waits for a program. */
static void send_event(struct clients *c, uint32_t i, struct window_event e) {
    struct window_slot *s = &c->control->slot[i];
    uint32_t written = atomic_load_explicit(&s->events_written, memory_order_relaxed);
    if (written - atomic_load_explicit(&s->events_read, memory_order_acquire) >= WINDOW_RING) {
        return;
    }
    s->event[written % WINDOW_RING] = e;
    atomic_store_explicit(&s->events_written, written + 1u, memory_order_release);
    atomic_fetch_add(&s->event_wake, 1u);
    if (c->ports.wake != NULL) {
        c->ports.wake(&s->event_wake);
    }
}

/* ── the requests, checked ────────────────────────────────────────────────── */

static struct client_window *window_of(struct client *cl, uint32_t handle) {
    for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
        if (handle != 0 && cl->win[k].handle == handle) {
            return &cl->win[k];
        }
    }
    return NULL;
}

/* Whether a create's pixels lie wholly inside the program's surface area. */
static bool fits(const struct window_request *r) {
    uint64_t end = (uint64_t)r->offset + ((uint64_t)r->stride * (uint64_t)(r->h - 1) + (uint64_t)r->w) * 4u;
    return r->w > 0 && r->h > 0 && r->w <= WINDOW_SIDE_MAX && r->h <= WINDOW_SIDE_MAX &&
           r->stride >= (uint32_t)r->w && r->stride <= WINDOW_SIDE_MAX && r->offset % 4u == 0 &&
           end <= WINDOW_SURFACE_BYTES;
}

static void copy_title(char *to, const char *from) {
    memcpy(to, from, WINDOW_TITLE_MAX - 1u);
    to[WINDOW_TITLE_MAX - 1u] = '\0'; /* a program's string: cut at its room */
}

/* The tab drawn: with a zoom box when the program resizes the window. */
static void draw_frame(struct clients *c, const struct client_window *w) {
    if (!w->popup) {
        chrome_refresh(c->scene, w->scene_id, c->font, w->title, w->resizable, &w->tabs);
    }
}

/* Where the next window goes: cascading down from the top left. */
static struct canvas_rect place_for(struct clients *c, int32_t w, int32_t h) {
    return rect_cascade((struct canvas_rect){FIRST_X, FIRST_Y, w, h}, c->placed++, CASCADE, scene_zoom_area(c->scene));
}

/* A free window entry of the connection, or NULL. */
static struct client_window *free_window_of(struct client *cl) {
    for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
        if (cl->win[k].handle == 0) {
            return &cl->win[k];
        }
    }
    return NULL;
}

static bool create(struct clients *c, uint32_t i, const struct window_request *r) {
    struct client *cl = &c->client[i];
    struct client_window *slot = free_window_of(cl);
    struct canvas surface;
    if (slot == NULL || r->handle == 0 || window_of(cl, r->handle) != NULL || cl->surface == NULL || !fits(r)) {
        return false;
    }
    surface = (struct canvas){cl->surface + r->offset / 4u, r->w, r->h, (int32_t)r->stride};
    slot->scene_id = scene_open_on(c->scene, place_for(c, r->w, r->h), surface, true);
    if (slot->scene_id == 0) {
        return false;
    }
    slot->handle = r->handle;
    copy_title(slot->title, r->title);
    draw_frame(c, slot);
    return true;
}

/* A pop-up of one of the program's windows: bare, where the program says
 * from that window's top left, on top. Checked as a create is, and its
 * window must be the program's own and no pop-up itself. */
static bool create_popup(struct clients *c, uint32_t i, const struct window_request *r) {
    struct client *cl = &c->client[i];
    struct client_window *slot = free_window_of(cl), *of = window_of(cl, r->reserved[0]);
    struct canvas_rect at;
    struct canvas surface;
    if (slot == NULL || of == NULL || of->popup || r->handle == 0 || window_of(cl, r->handle) != NULL ||
        cl->surface == NULL || !fits(r) || scene_place(c->scene, of->scene_id, &at) != 0) {
        return false;
    }
    surface = (struct canvas){cl->surface + r->offset / 4u, r->w, r->h, (int32_t)r->stride};
    slot->scene_id = scene_open_on(c->scene, (struct canvas_rect){at.x + r->x, at.y + r->y, r->w, r->h}, surface, false);
    if (slot->scene_id == 0) {
        return false;
    }
    scene_set_bare(c->scene, slot->scene_id);
    slot->handle = r->handle;
    slot->popup = true;
    slot->popup_of = of->handle;
    return true;
}

/* The window's said list forgotten: its content is its pixels again. */
static void unsay(struct clients *c, struct client_window *w) {
    scene_say(c->scene, w->scene_id, NULL, false);
    free(w->said.items), free(w->said.words);
    w->said = (struct canvas_list){0};
}

static void close_window(struct clients *c, struct client_window *w) {
    unsay(c, w);
    scene_close(c->scene, w->scene_id);
    memset(w, 0, sizeof *w);
}

/* **A said list is a program's memory until it is copied, and is checked as
 * it is copied**: where it lies and how much it claims are read once, held
 * against the surface's end and the protocol's limits, and only then are
 * its items and words copied to memory of the server's own. What the items
 * say is checked again by whoever draws them (list.h). False for a list that
 * does not lie in the surface, claims too much, or finds no memory. */
static bool copy_said(const struct client *cl, uint32_t offset, struct canvas_list *out) {
    const uint8_t *surface = (const uint8_t *)cl->surface;
    struct window_said claimed;
    uint64_t items_bytes, end;
    if (surface == NULL || offset % 4u != 0 || (uint64_t)offset + sizeof claimed > WINDOW_SURFACE_BYTES) {
        return false;
    }
    memcpy(&claimed, surface + offset, sizeof claimed);
    items_bytes = (uint64_t)claimed.items * sizeof(struct canvas_item);
    end = (uint64_t)offset + sizeof claimed + items_bytes + claimed.words_bytes;
    if (claimed.items > WINDOW_SAID_ITEMS || claimed.words_bytes > WINDOW_SAID_WORDS || end > WINDOW_SURFACE_BYTES) {
        return false;
    }
    out->items = malloc(items_bytes + 1u), out->words = malloc((size_t)claimed.words_bytes + 1u);
    if (out->items == NULL || out->words == NULL) {
        return false;
    }
    memcpy(out->items, surface + offset + sizeof claimed, items_bytes);
    memcpy(out->words, surface + offset + sizeof claimed + items_bytes, claimed.words_bytes);
    out->count = out->room = claimed.items, out->words_used = out->words_room = claimed.words_bytes;
    return true;
}

/* REQ_SAY: the window's content is the list its program wrote at `offset`.
 * A pop-up keeps its pixels (its list would need its place among windows). */
static void say(struct clients *c, uint32_t i, struct client_window *w, const struct window_request *r) {
    struct canvas_list said = {0};
    unsay(c, w);
    if (w->popup || !copy_said(&c->client[i], r->offset, &said)) {
        free(said.items), free(said.words);
        return;
    }
    w->said = said;
    scene_say(c->scene, w->scene_id, &w->said, r->x == 1);
}

static void damage(struct clients *c, struct client_window *w, const struct window_request *r) {
    scene_window_changed(c->scene, w->scene_id, (struct canvas_rect){r->x, r->y, r->w, r->h});
    w->damages++;
}

uint64_t clients_damages_of(const struct clients *c, uint32_t id) {
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
            if (c->client[i].win[k].handle != 0 && c->client[i].win[k].scene_id == id) {
                return c->client[i].win[k].damages;
            }
        }
    }
    return 0;
}

/* A window that grew past the screen's right side or its foot is moved back
 * onto the screen, as far as keeping its top left on it allows: a player
 * that takes its film's size where it happened to open would otherwise hang
 * over the edge with its controls out of reach. */
static void keep_on_screen(struct scene *s, uint32_t id) {
    struct canvas_rect at;
    int32_t x, y;
    if (scene_place(s, id, &at) != 0) {
        return;
    }
    x = at.x + at.w > s->back.width ? s->back.width - at.w : at.x;
    y = at.y + at.h > s->back.height ? s->back.height - at.h : at.y;
    x = x < 0 ? 0 : x, y = y < 0 ? 0 : y;
    if (x != at.x || y != at.y) {
        scene_move(s, id, x, y);
    }
}

/* A resize: the same checks as a create, on the program's own window. */
static bool resize(struct clients *c, uint32_t i, struct client_window *w, const struct window_request *r) {
    struct client *cl = &c->client[i];
    struct canvas surface;
    if (cl->surface == NULL || !fits(r)) {
        return false;
    }
    surface = (struct canvas){cl->surface + r->offset / 4u, r->w, r->h, (int32_t)r->stride};
    if (scene_resize(c->scene, w->scene_id, surface) != 0) {
        return false;
    }
    unsay(c, w); /* said for the size it had */
    if (!w->zoomed) { /* a maximized or full-screen window is where the desktop put it (above the screen's top, for full screen) */
        keep_on_screen(c->scene, w->scene_id);
    }
    draw_frame(c, w);
    return true;
}

/* The rectangle a show says changed, inside the picture; all of it when
 * the show names none, or names one that is not inside. */
static struct canvas_rect changed_of(const struct window_request *r) {
    int32_t cw = (int32_t)r->reserved[0], ch = (int32_t)r->reserved[1];
    bool inside = cw > 0 && ch > 0 && r->x >= 0 && r->y >= 0 && cw <= r->w - r->x && ch <= r->h - r->y;
    return inside ? (struct canvas_rect){r->x, r->y, cw, ch} : (struct canvas_rect){0, 0, r->w, r->h};
}

/* The rows the GPU drew into this picture since it was last shown: this
 * show's and the one before's (the program keeps two pictures), or all of
 * them for the first show at this size. They are made fresh for reading. */
static void freshen(struct clients *c, uint32_t i, struct client_window *w, const struct window_request *r,
                    struct canvas_rect changed) {
    bool first = w->shown_h != r->h;
    int32_t from = first || w->shown_from < changed.y ? (first ? 0 : w->shown_from) : changed.y;
    int32_t to = first || w->shown_to > changed.y + changed.h ? (first ? r->h : w->shown_to) : changed.y + changed.h;
    w->shown_h = r->h, w->shown_from = changed.y, w->shown_to = changed.y + changed.h;
    if (c->ports.fresh != NULL && to > from) {
        c->ports.fresh(i, r->offset + (uint32_t)from * r->stride * 4u, (uint32_t)(to - from) * r->stride * 4u);
    }
}

/* The picture at another place of the surface, drawn by the GPU: made fresh
 * for reading first, then its changed part composed. A place that does not
 * fit, or a size that is not the window's, changes nothing.
 *
 * **The program is told at once (EV_SHOWN), not after the frame.** What it
 * waits to hear is that the picture it showed before is no longer read, so
 * that it may draw into it; and that is so from here on: requests are taken
 * between two compositions, none is under way, and the next reads the
 * picture named now. Told after the composing (as it was for some hours of
 * 2026-12-27) the word took 26 ms on average, and a browser that waits for
 * it showed 18 pictures a second of a film that came at 30. */
static void show(struct clients *c, uint32_t i, struct client_window *w, const struct window_request *r) {
    struct client *cl = &c->client[i];
    struct canvas_rect changed;
    if (cl->surface == NULL || !fits(r)) {
        send_event(c, i, (struct window_event){.kind = EV_SHOWN, .handle = w->handle}); /* nothing will be composed */
        return;
    }
    changed = changed_of(r);
    freshen(c, i, w, r, changed);
    if (scene_show(c->scene, w->scene_id, (struct canvas){cl->surface + r->offset / 4u, r->w, r->h, (int32_t)r->stride},
                   r->reserved[2] == 1u, changed) == 0) {
        w->damages++;
    }
    send_event(c, i, (struct window_event){.kind = EV_SHOWN, .handle = w->handle});
}

/* A small tab set, changed or taken away. Everything is the program's word:
 * an index or a state there is none of is refused, the name is cut at its
 * room, and a tab made active is the window's only active one. */
static void set_tab(struct clients *c, struct client_window *w, const struct window_request *r) {
    struct chrome_small_tab *t;
    if (r->x < 0 || r->x >= (int32_t)WINDOW_TABS || r->y < TAB_GONE || r->y > TAB_ACTIVE) {
        return;
    }
    for (uint32_t i = 0; r->y == TAB_ACTIVE && i < WINDOW_TABS; i++) {
        w->tabs.tab[i].active = false;
    }
    t = &w->tabs.tab[r->x];
    *t = (struct chrome_small_tab){.shown = r->y != TAB_GONE, .active = r->y == TAB_ACTIVE, .closable = r->h == 1,
                                   .colour = (uint32_t)r->w & 0xffffffu};
    memcpy(t->label, r->title, WINDOW_TAB_LABEL - 1u);
    draw_frame(c, w);
}

/* One request, already copied out of the program's memory. */
static void handle(struct clients *c, uint32_t i, const struct window_request *r) {
    struct client_window *w = window_of(&c->client[i], r->handle);
    if (r->kind == REQ_CREATE) {
        bool ok = create(c, i, r);
        send_event(c, i, (struct window_event){.kind = EV_CREATED, .handle = r->handle, .ok = ok});
    } else if (r->kind == REQ_POPUP) {
        bool ok = create_popup(c, i, r);
        send_event(c, i, (struct window_event){.kind = EV_CREATED, .handle = r->handle, .ok = ok});
    } else if (w != NULL && r->kind == REQ_DAMAGE) {
        damage(c, w, r);
    } else if (w != NULL && r->kind == REQ_SHOW) {
        show(c, i, w, r);
    } else if (w != NULL && r->kind == REQ_SAY) {
        say(c, i, w, r);
    } else if (w != NULL && r->kind == REQ_TITLE) {
        copy_title(w->title, r->title);
        draw_frame(c, w);
    } else if (w != NULL && r->kind == REQ_TAB) {
        set_tab(c, w, r);
    } else if (w != NULL && r->kind == REQ_CLOSE) {
        close_window(c, w);
    } else if (r->kind == REQ_ACTIVATE) {
        scene_raise(c->scene, r->x > 0 ? (uint32_t)r->x : 0);
    } else if (w != NULL && r->kind == REQ_CURSOR) {
        w->pointer = r->x > 0 && (uint32_t)r->x < POINTER_SHAPES ? (uint32_t)r->x : POINTER_ARROW;
    } else if (w != NULL && r->kind == REQ_FULLSCREEN && c->ports.fullscreen != NULL) {
        c->ports.fullscreen(w->scene_id, r->x != 0);
    } else if (w != NULL && r->kind == REQ_RESIZABLE) {
        w->resizable = true;
        draw_frame(c, w);
    } else if (r->kind == REQ_RESIZE) {
        bool ok = w != NULL && resize(c, i, w, r);
        send_event(c, i, (struct window_event){.kind = EV_RESIZED, .handle = r->handle, .ok = ok});
    }
}

static void read_requests(struct clients *c, uint32_t i) {
    struct window_slot *s = &c->control->slot[i];
    uint32_t written = atomic_load_explicit(&s->requests_written, memory_order_acquire);
    uint32_t read = atomic_load_explicit(&s->requests_read, memory_order_relaxed);
    if (written - read > WINDOW_RING) {
        read = written - WINDOW_RING; /* a program that ran ahead loses its oldest */
    }
    for (; read != written; read++) {
        struct window_request r = s->request[read % WINDOW_RING]; /* copied once: the program's memory */
        handle(c, i, &r);
    }
    atomic_store_explicit(&s->requests_read, written, memory_order_release);
}

/* A program gone: its windows closed and its connection freed for another. */
static void reap(struct clients *c, uint32_t i) {
    struct window_slot *s = &c->control->slot[i];
    for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
        if (c->client[i].win[k].handle != 0) {
            close_window(c, &c->client[i].win[k]);
        }
    }
    memset(s->request, 0, sizeof s->request);
    atomic_store(&s->requests_read, 0u), atomic_store(&s->requests_written, 0u);
    atomic_store(&s->events_read, 0u), atomic_store(&s->events_written, 0u);
    s->pid = 0; /* before it is free: the next owner's claim must not be read with this one's pid */
    atomic_store_explicit(&s->state, SLOT_FREE, memory_order_release);
}

/* A connection's windows' tabs drawn again: their titles in the ink of now. */
static void frames_again(struct clients *c, uint32_t i) {
    for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
        if (c->client[i].win[k].scene_id != 0) {
            draw_frame(c, &c->client[i].win[k]);
        }
    }
}

void clients_look(struct clients *c, uint32_t word) {
    if (c->control == NULL) {
        return;
    }
    atomic_store(&c->control->look, word);
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        if (atomic_load_explicit(&c->control->slot[i].state, memory_order_acquire) == SLOT_TAKEN) {
            send_event(c, i, (struct window_event){.kind = EV_LOOK});
        }
        frames_again(c, i);
    }
}

void clients_poll(struct clients *c) {
    if (c->control == NULL) {
        return;
    }
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        struct window_slot *s = &c->control->slot[i];
        uint32_t state = atomic_load_explicit(&s->state, memory_order_acquire);
        if (state == SLOT_LEAVING) {
            reap(c, i); /* its program said goodbye */
            continue;
        }
        if (state != SLOT_TAKEN) {
            continue;
        }
        if (s->pid == 0) {
            continue; /* claimed this instant, its owner's pid not written yet: not a dead one */
        }
        if (!c->ports.alive(s->pid)) {
            reap(c, i);
            continue;
        }
        read_requests(c, i);
    }
}

/* ── input ────────────────────────────────────────────────────────────────── */

bool clients_owner(const struct clients *c, uint32_t id, uint32_t *slot, uint32_t *handle) {
    for (uint32_t i = 0; c->control != NULL && id != 0 && i < WINDOW_SLOTS; i++) {
        for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
            if (c->client[i].win[k].handle != 0 && c->client[i].win[k].scene_id == id) {
                *slot = i, *handle = c->client[i].win[k].handle;
                return true;
            }
        }
    }
    return false;
}

bool clients_on_close(const struct clients *c, uint32_t id, int32_t x, int32_t y) {
    uint32_t i, handle;
    struct canvas_rect at;
    const struct client_window *w = clients_owner(c, id, &i, &handle) ? window_of((struct client *)&c->client[i], handle) : NULL;
    return w != NULL && !w->popup && scene_place(c->scene, id, &at) == 0 && chrome_on_close(x - at.x, y - at.y);
}

/* The record of scene window `id`, with its connection in *slot; NULL when
 * it is no program's. */
static struct client_window *window_by_id(const struct clients *c, uint32_t id, uint32_t *slot) {
    uint32_t handle;
    if (!clients_owner(c, id, slot, &handle)) {
        return NULL;
    }
    return window_of((struct client *)&c->client[*slot], handle);
}

bool clients_zoom(struct clients *c, uint32_t id, bool zoom, struct canvas_rect area) {
    uint32_t i = 0;
    struct client_window *w = window_by_id(c, id, &i);
    struct canvas_rect to = area;
    if (w == NULL || !w->resizable || w->zoomed == zoom || (zoom && scene_place(c->scene, id, &w->before) != 0)) {
        return w != NULL && w->resizable;
    }
    to = zoom ? area : w->before;
    w->zoomed = zoom;
    scene_move(c->scene, id, to.x, to.y);
    send_event(c, i, (struct window_event){.kind = EV_CONFIGURE, .handle = w->handle, .x = to.w, .y = to.h});
    return true;
}

bool clients_zoomed(const struct clients *c, uint32_t id) {
    uint32_t i = 0;
    const struct client_window *w = window_by_id(c, id, &i);
    return w != NULL && w->zoomed;
}

bool clients_on_zoom(const struct clients *c, uint32_t id, int32_t x, int32_t y) {
    uint32_t i = 0;
    const struct client_window *w = window_by_id(c, id, &i);
    const struct window *win = NULL;
    for (uint32_t k = 0; w != NULL && w->resizable && k < SCENE_WINDOWS_MAX && win == NULL; k++) {
        win = c->scene->window[k].id == id ? &c->scene->window[k] : NULL;
    }
    return win != NULL && chrome_on_zoom(&win->tab, x - win->at.x, y - win->at.y);
}

bool clients_tab_pressed(struct clients *c, uint32_t id, int32_t x, int32_t y) {
    uint32_t i = 0;
    const struct client_window *w = window_by_id(c, id, &i);
    struct canvas_rect at;
    int32_t from, tab;
    bool on_close = false;
    if (w == NULL || w->popup || scene_place(c->scene, id, &at) != 0) {
        return false;
    }
    from = chrome_small_tabs_from(c->font, w->title, at.w, w->resizable);
    tab = chrome_small_tab_at(c->font, &w->tabs, from, at.w - CHROME_TAB_FLARE, x - at.x, y - at.y, &on_close);
    if (tab >= 0) {
        send_event(c, i, (struct window_event){.kind = EV_TAB, .handle = w->handle, .x = tab, .y = on_close ? 1 : 0});
    }
    return tab >= 0;
}

bool clients_ask_close(struct clients *c, uint32_t id) {
    uint32_t i, handle;
    if (!clients_owner(c, id, &i, &handle)) {
        return false;
    }
    send_event(c, i, (struct window_event){.kind = EV_CLOSE, .handle = handle});
    return true;
}

void clients_pointer(struct clients *c, uint32_t id, int32_t x, int32_t y, uint32_t buttons) {
    uint32_t i, handle;
    struct canvas_rect at;
    if (!clients_owner(c, id, &i, &handle) || scene_place(c->scene, id, &at) != 0) {
        return;
    }
    x -= at.x, y -= at.y;
    if ((buttons & 1u) != 0 && chrome_on_close(x, y)) {
        send_event(c, i, (struct window_event){.kind = EV_CLOSE, .handle = handle});
    } else if (y >= CHROME_TITLE_HEIGHT) {
        send_event(c, i, (struct window_event){.kind = EV_POINTER, .handle = handle, .x = x, .y = y,
                                              .buttons = buttons});
    }
}

uint32_t clients_pointer_shape(const struct clients *c, uint32_t id, int32_t y) {
    uint32_t i, handle;
    struct canvas_rect at;
    if (!clients_owner(c, id, &i, &handle) || scene_place(c->scene, id, &at) != 0) {
        return POINTER_ARROW;
    }
    for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
        const struct client_window *w = &c->client[i].win[k];
        if (w->handle == handle) {
            return w->popup || y - at.y >= CHROME_TITLE_HEIGHT ? w->pointer : POINTER_ARROW;
        }
    }
    return POINTER_ARROW;
}

void clients_key(struct clients *c, uint32_t id, uint32_t keysym, bool down) {
    uint32_t i, handle;
    if (clients_owner(c, id, &i, &handle)) {
        const struct client_window *w = window_of(&c->client[i], handle);
        handle = w != NULL && w->popup ? w->popup_of : handle; /* a menu takes no keys of its own */
        send_event(c, i, (struct window_event){.kind = EV_KEY, .handle = handle, .keysym = keysym, .down = down});
    }
}

void clients_pad(struct clients *c, uint32_t id, uint32_t n, const struct pad *p) {
    uint32_t i, handle;
    if (clients_owner(c, id, &i, &handle)) {
        const struct client_window *w = window_of(&c->client[i], handle);
        send_event(c, i, pads_event(w != NULL && w->popup ? w->popup_of : handle, n, p));
    }
}

uint32_t clients_pid(const struct clients *c, uint32_t id) {
    uint32_t i, handle;
    return clients_owner(c, id, &i, &handle) ? c->control->slot[i].pid : 0; /* the connection's own word of who it is */
}

void clients_tasks(const struct clients *c, struct panel_state *st, uint32_t top) {
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        for (uint32_t k = 0; k < CLIENT_WINDOWS_MAX; k++) {
            const struct client_window *w = &c->client[i].win[k];
            if (w->handle != 0 && w->scene_id != 0 && !w->popup) {
                panel_add_task(st, w->scene_id, launch_icon_for(w->title), w->title, NULL, PANEL_MARK_DOT, top);
            }
        }
    }
}
