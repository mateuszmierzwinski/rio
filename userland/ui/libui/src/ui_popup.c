#include "ui_popup.h"

#include <stddef.h>
#include <string.h>

#include "effects.h"
#include "look.h"

#define TEXT_PX 13.0f
#define FIXED_CHAR 8 /* a character's width with no font */
#define LINE_HEIGHT 9
#define PAD 6
#define SIDE 14  /* a row's words from the list's edge */
#define ARROW 18 /* room for the mark of a row that opens a list */
#define MIN_W 150
#define HOT canvas_rgba(47, 111, 192, 255)
#define WHITE canvas_rgba(255, 255, 255, 255)

void ui_popup_close(struct ui_popup *p) {
    p->open = false;
    p->hot = p->sub_of = p->sub_hot = UI_POPUP_NONE;
}

void ui_popup_open(struct ui_popup *p, const struct canvas_font *font, const struct ui_popup_item *item, uint32_t items,
                   struct canvas_rect window, int32_t x, int32_t y) {
    *p = (struct ui_popup){.item = item, .items = items, .font = font, .open = items != 0, .x = x, .y = y,
                           .win_w = window.w, .win_h = window.h, .top = window.y, .hot = UI_POPUP_NONE,
                           .sub_of = UI_POPUP_NONE, .sub_hot = UI_POPUP_NONE, .was_down = true};
}

static int32_t width_of(const struct ui_popup *p, const char *text) {
    return p->font != NULL ? canvas_text_width(p->font, TEXT_PX, text) : (int32_t)strlen(text) * FIXED_CHAR;
}

static int32_t row_height(const struct ui_popup_item *it) {
    return it->label != NULL ? UI_POPUP_ROW : LINE_HEIGHT;
}

/* A list's size by its rows' words. */
static void size_of(const struct ui_popup *p, const struct ui_popup_item *item, uint32_t items, int32_t *w, int32_t *h) {
    int32_t widest = 0;
    *h = 2 * PAD;
    for (uint32_t i = 0; i < items; i++) {
        int32_t wide = item[i].label != NULL ? width_of(p, item[i].label) + (item[i].sub != NULL ? ARROW : 0) : 0;
        widest = wide > widest ? wide : widest;
        *h += row_height(&item[i]);
    }
    *w = widest + 2 * SIDE < MIN_W ? MIN_W : widest + 2 * SIDE;
}

/* `at` moved so that a list `w` by `h` there lies in the window. */
static int32_t kept_in(int32_t at, int32_t size, int32_t low, int32_t high) {
    at = at + size > high ? high - size : at;
    return at < low ? low : at;
}

struct canvas_rect ui_popup_rect(const struct ui_popup *p) {
    int32_t w = 0, h = 0;
    size_of(p, p->item, p->items, &w, &h);
    return (struct canvas_rect){kept_in(p->x, w, 0, p->win_w), kept_in(p->y, h, p->top, p->win_h), w, h};
}

/* Where row `index` of a list at `list` begins. */
static int32_t row_top(const struct ui_popup_item *item, struct canvas_rect list, int32_t index) {
    int32_t y = list.y + PAD;
    for (int32_t i = 0; i < index; i++) {
        y += row_height(&item[i]);
    }
    return y;
}

struct canvas_rect ui_popup_sub_rect(const struct ui_popup *p) {
    struct canvas_rect main = ui_popup_rect(p);
    const struct ui_popup_item *of = p->sub_of >= 0 ? &p->item[p->sub_of] : NULL;
    int32_t w = 0, h = 0, x;
    if (of == NULL || of->sub == NULL) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    size_of(p, of->sub, of->subs, &w, &h);
    x = main.x + main.w - 4 + w > p->win_w ? main.x - w + 4 : main.x + main.w - 4; /* beside it: right, else left */
    return (struct canvas_rect){x < 0 ? 0 : x, kept_in(row_top(p->item, main, p->sub_of) - PAD, h, p->top, p->win_h), w, h};
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The row of a list at `list` under (x, y), or UI_POPUP_NONE: outside it, or on a line. */
static int32_t row_at(const struct ui_popup_item *item, uint32_t items, struct canvas_rect list, int32_t x, int32_t y) {
    int32_t top = list.y + PAD;
    for (uint32_t i = 0; inside(list, x, y) && i < items; i++) {
        int32_t h = row_height(&item[i]);
        if (y >= top && y < top + h) {
            return item[i].label != NULL ? (int32_t)i : UI_POPUP_NONE;
        }
        top += h;
    }
    return UI_POPUP_NONE;
}

/* The pointer moved: the rows under it are marked, and the second list
 * follows the first's marked row (it stays while the pointer is on it). */
static bool point(struct ui_popup *p, int32_t x, int32_t y) {
    struct canvas_rect sub = ui_popup_sub_rect(p);
    int32_t hot = p->hot, sub_of = p->sub_of, sub_hot = UI_POPUP_NONE;
    if (sub.w != 0 && inside(sub, x, y)) {
        sub_hot = row_at(p->item[p->sub_of].sub, p->item[p->sub_of].subs, sub, x, y);
    } else {
        hot = row_at(p->item, p->items, ui_popup_rect(p), x, y);
        sub_of = hot >= 0 && p->item[hot].sub != NULL && !p->item[hot].disabled ? hot : (hot >= 0 ? UI_POPUP_NONE : sub_of);
    }
    if (hot == p->hot && sub_of == p->sub_of && sub_hot == p->sub_hot) {
        return false;
    }
    p->hot = hot, p->sub_of = sub_of, p->sub_hot = sub_hot;
    return true;
}

/* What a press where the pointer is chooses: the row's number, 0 for a row
 * that only opens a list or cannot be chosen. `*shut` when the popup closes. */
static uint32_t press(struct ui_popup *p, int32_t x, int32_t y, bool *shut) {
    const struct ui_popup_item *it = NULL;
    if (p->sub_hot >= 0) {
        it = &p->item[p->sub_of].sub[p->sub_hot];
    } else if (p->hot >= 0 && inside(ui_popup_rect(p), x, y)) {
        it = &p->item[p->hot];
    }
    *shut = it == NULL ? !inside(ui_popup_rect(p), x, y) && !inside(ui_popup_sub_rect(p), x, y)
                       : (!it->disabled && it->sub == NULL);
    return it != NULL && *shut ? it->id : 0;
}

struct ui_popup_result ui_popup_pointer(struct ui_popup *p, int32_t x, int32_t y, uint32_t buttons) {
    struct ui_popup_result r = {.taken = p->open};
    bool down = (buttons & 5u) != 0, pressed = down && !p->was_down, shut = false; /* the left or the right button */
    p->was_down = down;
    if (!p->open) {
        return r;
    }
    r.changed = point(p, x, y);
    if (pressed) {
        r.chosen = press(p, x, y, &shut);
        if (shut) {
            ui_popup_close(p);
            r.changed = true;
        }
    }
    return r;
}

static void draw_list(const struct ui_popup *p, struct canvas *c, const struct ui_popup_item *item, uint32_t items,
                      struct canvas_rect list, int32_t hot) {
    int32_t y = list.y + PAD;
    canvas_round_rect(c, (struct canvas_rect){list.x - 1, list.y - 1, list.w + 2, list.h + 2}, 11, canvas_rgba(0, 0, 0, 46));
    canvas_round_rect(c, list, 10, look_field(252));
    for (uint32_t i = 0; i < items; i++) {
        bool lit = (int32_t)i == hot && !item[i].disabled;
        canvas_color ink = lit ? WHITE : (item[i].disabled ? look_grey() : look_ink());
        if (item[i].label == NULL) {
            canvas_fill_over(c, (struct canvas_rect){list.x + 10, y + LINE_HEIGHT / 2, list.w - 20, 1}, canvas_rgba(128, 128, 128, 90));
            y += LINE_HEIGHT;
            continue;
        }
        if (lit) {
            canvas_round_rect(c, (struct canvas_rect){list.x + 5, y + 1, list.w - 10, UI_POPUP_ROW - 2}, 7, HOT);
        }
        if (p->font != NULL) {
            (void)canvas_text(c, p->font, list.x + SIDE, y + 19, TEXT_PX, item[i].label, ink);
        }
        if (item[i].sub != NULL) {
            const float arrow[6] = {(float)(list.x + list.w) - 17.0f, (float)y + 9.0f, (float)(list.x + list.w) - 17.0f,
                                    (float)y + 19.0f, (float)(list.x + list.w) - 11.0f, (float)y + 14.0f};
            canvas_triangle(c, arrow, ink);
        }
        y += UI_POPUP_ROW;
    }
}

void ui_popup_draw(const struct ui_popup *p, struct canvas *c) {
    struct canvas_rect sub = ui_popup_sub_rect(p);
    if (!p->open) {
        return;
    }
    draw_list(p, c, p->item, p->items, ui_popup_rect(p), p->sub_of >= 0 ? p->sub_of : p->hot);
    if (sub.w != 0) {
        draw_list(p, c, p->item[p->sub_of].sub, p->item[p->sub_of].subs, sub, p->sub_hot);
    }
}
