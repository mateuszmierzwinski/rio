#include "look.h"
#include "chrome.h"

#include "launch.h"

#define MARGIN 10
#define CLOSE_X 12
#define CLOSE_SIDE 12
#define ICON_X 32
#define ICON_SIDE 18
#define TITLE_X 58
#define TITLE_PAD 16
#define TITLE_PX 15.0f
#define TAB_ROWS_FOR_PLACING 28 /* contents sit as in a 28-row tab: the padding taken off is the foot's */
#define INK look_ink()

struct canvas_rect chrome_content(const struct canvas *surface) {
    return (struct canvas_rect){MARGIN, CHROME_TITLE_HEIGHT + 6, surface->width - 2 * MARGIN,
                                surface->height - CHROME_TITLE_HEIGHT - 6 - MARGIN};
}

struct canvas_tab chrome_tab(const struct canvas_font *font, const char *title, int32_t window_width) {
    int32_t w = TITLE_X + TITLE_PAD + (font != NULL && title != NULL ? canvas_text_width(font, TITLE_PX, title) : 80);
    int32_t most = window_width - CHROME_TAB_FLARE;
    return (struct canvas_tab){.width = w < most ? w : most, .height = CHROME_TITLE_HEIGHT, .flare = CHROME_TAB_FLARE,
                               .corner = CHROME_TAB_CORNER};
}

bool chrome_on_zoom(const struct canvas_tab *t, int32_t x, int32_t y) {
    int32_t top = (TAB_ROWS_FOR_PLACING - CLOSE_SIDE) / 2;
    (void)t; /* the box stands by the close box, wherever the tab ends */
    return x >= CHROME_ZOOM_X && x < CHROME_ZOOM_X + CLOSE_SIDE && y >= top && y < top + CLOSE_SIDE;
}

bool chrome_on_close(int32_t x, int32_t y) {
    int32_t top = (TAB_ROWS_FOR_PLACING - CLOSE_SIDE) / 2;
    return x >= CLOSE_X && x < CLOSE_X + CLOSE_SIDE && y >= top && y < top + CLOSE_SIDE;
}

/* BeOS's box: a small square at x, lit from above. */
static void tab_box(struct canvas *c, int32_t x) {
    int32_t top = (TAB_ROWS_FOR_PLACING - CLOSE_SIDE) / 2;
    canvas_round_rect(c, (struct canvas_rect){x, top, CLOSE_SIDE, CLOSE_SIDE}, 3, 0xff98a2adu);
    canvas_round_rect(c, (struct canvas_rect){x + 1, top + 1, CLOSE_SIDE - 2, CLOSE_SIDE - 2}, 2, 0xfff4f6f8u);
    canvas_round_rect(c, (struct canvas_rect){x + 1, top + CLOSE_SIDE / 2, CLOSE_SIDE - 2, CLOSE_SIDE / 2 - 1}, 2,
                      0xffdde2e7u);
}

/* The zoom box, next to the close box (Matt, 2026-12-24): the box with a
 * smaller one inside its top left. */
static void zoom_box(struct canvas *c) {
    int32_t x = CHROME_ZOOM_X, top = (TAB_ROWS_FOR_PLACING - CLOSE_SIDE) / 2;
    tab_box(c, x);
    canvas_round_rect(c, (struct canvas_rect){x + 3, top + 3, 5, 5}, 1, 0xff98a2adu);
    canvas_round_rect(c, (struct canvas_rect){x + 4, top + 4, 3, 3}, 1, 0xfff4f6f8u);
}

/* What the tab holds: the close box, the zoom box by it when the window has
 * one (`shift`: the room it takes, 0 without), then the icon and the title
 * (cut to the tab). */
static void tab_contents(struct canvas *c, const struct canvas_tab *t, enum icon icon,
                         const struct canvas_font *font, const char *title, int32_t shift) {
    struct canvas clipped = *c;
    tab_box(c, CLOSE_X);
    if (shift != 0) {
        zoom_box(c);
    }
    icon_draw(c, icon, ICON_X + shift, (TAB_ROWS_FOR_PLACING - ICON_SIDE) / 2, ICON_SIDE);
    clipped.width = t->width < c->width ? t->width : c->width; /* a long title stops at the tab's end */
    if (font != NULL && title != NULL) {
        canvas_text(&clipped, font, TITLE_X + shift, TAB_ROWS_FOR_PLACING / 2 + 5, TITLE_PX, title, INK);
    }
}

/* ── a program's small tabs, after the title ──────────────────────────────── */

#define SMALL_TOP 5
#define SMALL_HEIGHT 19 /* down to the body's first row */
#define SMALL_GAP 3
#define SMALL_PAD 9
#define SMALL_MIN 44
#define SMALL_MAX 132
#define SMALL_PLUS 20
#define SMALL_PX 12.0f
#define SMALL_FALLBACK 60 /* with no font to measure by */
#define SMALL_CLOSE 16    /* the close box's room at the end of an active tab that has one */

static bool any_small_tab(const struct chrome_tabs *tabs) {
    for (uint32_t i = 0; tabs != NULL && i < WINDOW_TABS; i++) {
        if (tabs->tab[i].shown) {
            return true;
        }
    }
    return false;
}

static bool has_close_box(const struct chrome_small_tab *t) {
    return t->closable && t->active;
}

static int32_t small_width(const struct canvas_font *font, const struct chrome_small_tab *t) {
    int32_t w = font != NULL ? canvas_text_width(font, SMALL_PX, t->label) + 2 * SMALL_PAD : SMALL_FALLBACK;
    w = w < SMALL_MIN ? SMALL_MIN : (w > SMALL_MAX ? SMALL_MAX : w);
    return w + (has_close_box(t) ? SMALL_CLOSE : 0);
}

/* Small tab `index`'s place (WINDOW_TAB_NEW: the "+" box's), laid from
 * `from` rightwards; false when it is not shown or would pass `most`. */
static bool small_place(const struct canvas_font *font, const struct chrome_tabs *tabs, int32_t from, int32_t most,
                        uint32_t index, struct canvas_rect *at) {
    int32_t x = from;
    for (uint32_t i = 0; i < index && i < WINDOW_TABS; i++) {
        x += tabs->tab[i].shown ? small_width(font, &tabs->tab[i]) + SMALL_GAP : 0;
    }
    if (index < WINDOW_TABS && !tabs->tab[index].shown) {
        return false;
    }
    *at = (struct canvas_rect){x, SMALL_TOP, index < WINDOW_TABS ? small_width(font, &tabs->tab[index]) : SMALL_PLUS,
                               SMALL_HEIGHT};
    return x + at->w <= most;
}

/* Where the strip ends: after the last small tab and the "+" that fit. */
static int32_t small_end(const struct canvas_font *font, const struct chrome_tabs *tabs, int32_t from, int32_t most) {
    struct canvas_rect at;
    int32_t end = from;
    for (uint32_t i = 0; any_small_tab(tabs) && i <= WINDOW_TABS; i++) {
        if (small_place(font, tabs, from, most, i, &at)) {
            end = at.x + at.w + SMALL_GAP;
        }
    }
    return end;
}

int32_t chrome_small_tab_at(const struct canvas_font *font, const struct chrome_tabs *tabs, int32_t from,
                            int32_t most, int32_t x, int32_t y, bool *on_close) {
    struct canvas_rect at;
    *on_close = false;
    for (uint32_t i = 0; any_small_tab(tabs) && i <= WINDOW_TABS; i++) {
        if (small_place(font, tabs, from, most, i, &at) && x >= at.x && x < at.x + at.w && y >= at.y &&
            y < at.y + at.h) {
            *on_close = i < WINDOW_TABS && has_close_box(&tabs->tab[i]) && x >= at.x + at.w - SMALL_CLOSE;
            return (int32_t)i;
        }
    }
    return -1;
}

/* One small tab: a lower, rounded piece of glass, lighter when it is the
 * one showing, tinted with its colour when it has one, its name cut to it. */
static void small_tab(struct canvas *c, const struct canvas_font *font, const struct chrome_small_tab *t,
                      struct canvas_rect at) {
    struct canvas clipped = *c;
    canvas_round_rect(c, at, 5, look_glass(t->active ? 170 : 70));
    if (t->colour != 0) {
        canvas_round_rect(c, at, 5, canvas_rgba((uint8_t)(t->colour >> 16), (uint8_t)(t->colour >> 8),
                                                (uint8_t)t->colour, t->active ? 130 : 70));
    }
    int32_t text_end = at.x + at.w - SMALL_PAD / 2 - (has_close_box(t) ? SMALL_CLOSE : 0);
    clipped.width = text_end < c->width ? text_end : c->width;
    if (font != NULL) {
        canvas_text(&clipped, font, at.x + SMALL_PAD, at.y + 14, SMALL_PX, t->label, t->active ? INK : look_grey());
    }
    if (font != NULL && has_close_box(t)) {
        canvas_text(c, font, at.x + at.w - SMALL_CLOSE + 2, at.y + 14, SMALL_PX, "\xc3\x97", look_grey()); /* a multiplication sign */
    }
}

static void small_tabs(struct canvas *c, const struct canvas_font *font, const struct chrome_tabs *tabs,
                       int32_t from, int32_t most) {
    struct canvas_rect at;
    for (uint32_t i = 0; any_small_tab(tabs) && i < WINDOW_TABS; i++) {
        if (small_place(font, tabs, from, most, i, &at)) {
            small_tab(c, font, &tabs->tab[i], at);
        }
    }
    if (any_small_tab(tabs) && small_place(font, tabs, from, most, WINDOW_TAB_NEW, &at) && font != NULL) {
        canvas_round_rect(c, at, 5, look_glass(70));
        canvas_text(c, font, at.x + 6, at.y + 14, SMALL_PX + 2.0f, "+", INK);
    }
}

/* The light on the tab's top edge. Its frosting, and the body's, is the
 * scene's veil over the glass: one surface, as in the concept, the same under
 * the server's windows and programs'. */
static void tab_glass(struct canvas *c, const struct canvas_tab *t) {
    canvas_fill_over(c, (struct canvas_rect){0, 0, t->width + t->flare, 1}, look_glass(220));
}

/* A hairline round the body's sides and foot, so light glass reads against light glass. */
static void body_edge(struct canvas *c, int32_t top) {
    const canvas_color edge = canvas_rgba(120, 135, 150, 70);
    canvas_fill_over(c, (struct canvas_rect){0, 0, 1, c->height}, edge); /* the tab's left side too */
    canvas_fill_over(c, (struct canvas_rect){c->width - 1, top, 1, c->height - top}, edge);
    canvas_fill_over(c, (struct canvas_rect){0, c->height - 1, c->width, 1}, edge);
}

static void draw(struct canvas *c, const struct canvas_tab *t, int32_t radius, enum icon icon,
                 const struct canvas_font *font, const char *title, int32_t shift) {
    canvas_fill(c, (struct canvas_rect){0, 0, c->width, c->height}, 0);
    tab_glass(c, t);
    body_edge(c, t->height);
    tab_contents(c, t, icon, font, title, shift);
    canvas_tab_shape(c, t, radius);
}

void chrome_dress(struct scene *s, uint32_t id, enum icon icon, const struct canvas_font *font, const char *title) {
    struct canvas *surface = scene_surface(s, id);
    struct canvas_tab t;
    if (surface == NULL) {
        return;
    }
    t = chrome_tab(font, title, surface->width);
    draw(surface, &t, s->radius, icon, font, title, 0);
    scene_set_tab(s, id, t);
    scene_window_changed(s, id, (struct canvas_rect){0, 0, surface->width, surface->height});
}

int32_t chrome_small_tabs_from(const struct canvas_font *font, const char *title, int32_t window_width, bool zoomable) {
    int32_t zoom = zoomable ? CHROME_ZOOM_ROOM : 0;
    return chrome_tab(font, title, window_width - zoom).width + zoom - TITLE_PAD / 2;
}

void chrome_refresh(struct scene *s, uint32_t id, const struct canvas_font *font, const char *title, bool zoomable,
                    const struct chrome_tabs *tabs) {
    struct canvas *frame = scene_frame(s, id);
    struct canvas_tab t;
    int32_t from, most, end;
    if (frame == NULL) {
        return;
    }
    t = chrome_tab(font, title, frame->width - (zoomable ? CHROME_ZOOM_ROOM : 0));
    t.width += zoomable ? CHROME_ZOOM_ROOM : 0;
    from = chrome_small_tabs_from(font, title, frame->width, zoomable);
    most = frame->width - CHROME_TAB_FLARE;
    end = small_end(font, tabs, from, most);
    t.width = end > t.width ? end : t.width; /* the tab grows to hold the small ones */
    draw(frame, &t, s->radius, launch_icon_for(title), font, title, zoomable ? CHROME_ZOOM_ROOM : 0);
    small_tabs(frame, font, tabs, from, most);
    scene_set_tab(s, id, t);
    scene_window_changed(s, id, (struct canvas_rect){0, 0, frame->width, frame->height});
}
