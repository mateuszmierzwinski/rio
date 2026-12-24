#include "ui_menu.h"

#include <stddef.h>
#include <string.h>

#include "effects.h"
#include "look.h"

#define BAR_X 8
#define TITLE_PAD 10
#define TEXT_PX 14.0f
#define FIXED_CHAR 8 /* a character's width with no font */
#define ITEM_HEIGHT 24
#define LINE_HEIGHT 9
#define LIST_PAD 6
#define MARK_ROOM 22
#define LIST_TAIL 26
#define HOT 0xff2f6fc0u
#define HOT_INK 0xffffffffu

void ui_menu_init(struct ui_menu *m, const struct canvas_font *font, int32_t top, struct ui_menu_title *title,
                  uint32_t titles) {
    *m = (struct ui_menu){.title = title, .titles = titles, .font = font, .top = top, .open = UI_MENU_NONE,
                          .hot = UI_MENU_NONE};
}

bool ui_menu_is_open(const struct ui_menu *m) {
    return m->open != UI_MENU_NONE;
}

void ui_menu_close(struct ui_menu *m) {
    m->open = m->hot = UI_MENU_NONE;
}

static int32_t width_of(const struct ui_menu *m, const char *text) {
    return m->font != NULL ? canvas_text_width(m->font, TEXT_PX, text) : (int32_t)strlen(text) * FIXED_CHAR;
}

struct canvas_rect ui_menu_title_rect(const struct ui_menu *m, uint32_t index) {
    int32_t x = BAR_X;
    for (uint32_t i = 0; i < index && i < m->titles; i++) {
        x += width_of(m, m->title[i].label) + 2 * TITLE_PAD;
    }
    return (struct canvas_rect){x, m->top, index < m->titles ? width_of(m, m->title[index].label) + 2 * TITLE_PAD : 0,
                                UI_MENU_HEIGHT};
}

static int32_t item_height(const struct ui_menu_item *it) {
    return it->label != NULL ? ITEM_HEIGHT : LINE_HEIGHT;
}

struct canvas_rect ui_menu_list_rect(const struct ui_menu *m, uint32_t index) {
    struct canvas_rect at = ui_menu_title_rect(m, index);
    const struct ui_menu_title *t = &m->title[index];
    int32_t widest = 0, tall = 2 * LIST_PAD;
    for (uint32_t i = 0; index < m->titles && i < t->items; i++) {
        int32_t w = t->item[i].label != NULL ? width_of(m, t->item[i].label) : 0;
        widest = w > widest ? w : widest;
        tall += item_height(&t->item[i]);
    }
    return (struct canvas_rect){at.x, at.y + UI_MENU_HEIGHT, MARK_ROOM + widest + LIST_TAIL, tall};
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The title at (x, y), or UI_MENU_NONE. */
static int32_t title_at(const struct ui_menu *m, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < m->titles; i++) {
        if (inside(ui_menu_title_rect(m, i), x, y)) {
            return (int32_t)i;
        }
    }
    return UI_MENU_NONE;
}

/* Item `index` of the open list's rows, as a rectangle. */
static struct canvas_rect item_rect(const struct ui_menu *m, uint32_t index) {
    struct canvas_rect list = ui_menu_list_rect(m, (uint32_t)m->open);
    const struct ui_menu_title *t = &m->title[m->open];
    int32_t y = list.y + LIST_PAD;
    for (uint32_t i = 0; i < index && i < t->items; i++) {
        y += item_height(&t->item[i]);
    }
    return (struct canvas_rect){list.x, y, list.w, item_height(&t->item[index])};
}

/* The item of the open list at (x, y) that can be chosen, or UI_MENU_NONE. */
static int32_t item_at(const struct ui_menu *m, int32_t x, int32_t y) {
    const struct ui_menu_title *t = &m->title[m->open];
    for (uint32_t i = 0; i < t->items; i++) {
        if (t->item[i].label != NULL && inside(item_rect(m, i), x, y)) {
            return (int32_t)i;
        }
    }
    return UI_MENU_NONE;
}

/* A press with a list open: an item is chosen, another title opens, the
 * open one or anywhere else shuts the list. */
static struct ui_menu_result press_while_open(struct ui_menu *m, int32_t x, int32_t y) {
    struct ui_menu_result r = {.taken = true, .changed = true};
    int32_t item = item_at(m, x, y), title = title_at(m, x, y);
    if (item != UI_MENU_NONE) {
        r.chosen = m->title[m->open].item[item].id;
    }
    if (title != UI_MENU_NONE && title != m->open) {
        m->open = title, m->hot = UI_MENU_NONE;
    } else {
        ui_menu_close(m);
    }
    return r;
}

/* The pointer moving with a list open: the item under it is marked, and a
 * title under it opens in the other's place. */
static struct ui_menu_result move_while_open(struct ui_menu *m, int32_t x, int32_t y) {
    int32_t title = title_at(m, x, y), open = m->open, hot = m->hot;
    if (title != UI_MENU_NONE) {
        m->open = title;
    }
    m->hot = title == UI_MENU_NONE ? item_at(m, x, y) : UI_MENU_NONE;
    return (struct ui_menu_result){.taken = true, .changed = m->open != open || m->hot != hot};
}

struct ui_menu_result ui_menu_pointer(struct ui_menu *m, int32_t x, int32_t y, uint32_t buttons) {
    bool down = (buttons & 1u) != 0, pressed = down && !m->was_down;
    int32_t title = title_at(m, x, y);
    m->was_down = down;
    if (ui_menu_is_open(m)) {
        return pressed ? press_while_open(m, x, y) : move_while_open(m, x, y);
    }
    if (pressed && title != UI_MENU_NONE) {
        m->open = title, m->hot = UI_MENU_NONE;
        return (struct ui_menu_result){.taken = true, .changed = true};
    }
    return (struct ui_menu_result){.taken = title != UI_MENU_NONE};
}

/* ── drawing ──────────────────────────────────────────────────────────────── */

static void draw_bar(const struct ui_menu *m, struct canvas *c) {
    for (uint32_t i = 0; i < m->titles; i++) {
        struct canvas_rect at = ui_menu_title_rect(m, i);
        if ((int32_t)i == m->open) {
            canvas_round_rect(c, (struct canvas_rect){at.x, at.y + 2, at.w, at.h - 4}, 5, look_field(190));
        }
        if (m->font != NULL) {
            canvas_text(c, m->font, at.x + TITLE_PAD, at.y + 17, TEXT_PX, m->title[i].label, look_ink());
        }
    }
}

static void draw_item(const struct ui_menu *m, struct canvas *c, uint32_t index) {
    const struct ui_menu_item *it = &m->title[m->open].item[index];
    struct canvas_rect at = item_rect(m, index);
    bool hot = (int32_t)index == m->hot;
    canvas_color ink = hot ? HOT_INK : look_ink();
    if (it->label == NULL) {
        canvas_fill_over(c, (struct canvas_rect){at.x + LIST_PAD, at.y + LINE_HEIGHT / 2, at.w - 2 * LIST_PAD, 1},
                         canvas_rgba(120, 135, 150, 110));
        return;
    }
    if (hot) {
        canvas_round_rect(c, (struct canvas_rect){at.x + 3, at.y, at.w - 6, at.h}, 5, HOT);
    }
    if (it->checked) {
        canvas_round_rect(c, (struct canvas_rect){at.x + 9, at.y + 9, 7, 7}, 3, ink);
    }
    if (m->font != NULL) {
        canvas_text(c, m->font, at.x + MARK_ROOM, at.y + 17, TEXT_PX, it->label, ink);
    }
}

/* The open list: a plate that hides what is under it, light by day and dark
 * at night, with a hairline round it. */
static void draw_list(const struct ui_menu *m, struct canvas *c) {
    struct canvas_rect list = ui_menu_list_rect(m, (uint32_t)m->open);
    struct canvas_rect rim = {list.x - 1, list.y - 1, list.w + 2, list.h + 2};
    canvas_round_rect(c, rim, 8, canvas_rgba(120, 135, 150, 160));
    canvas_round_rect(c, list, 7, look_dark() ? 0xff232c3bu : 0xfff6f8fau);
    for (uint32_t i = 0; i < m->title[m->open].items; i++) {
        draw_item(m, c, i);
    }
}

void ui_menu_draw(const struct ui_menu *m, struct canvas *c) {
    draw_bar(m, c);
    if (ui_menu_is_open(m)) {
        draw_list(m, c);
    }
}
