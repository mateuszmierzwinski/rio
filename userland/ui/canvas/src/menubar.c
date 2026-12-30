/* menubar — see menubar.h. */
#include "menubar.h"

#include <string.h>

#include "effects.h"
#include "look.h"

#define TITLE_PX 14.0f
#define TITLE_PAD 10 /* glass each side of a title's text */
#define SHEET_PAD 6
#define SHEET_MIN_W 150
#define NO_FONT_CHAR 8 /* a letter's width when there is no font to ask (tests) */

static int32_t text_width(const struct canvas_font *font, const char *text) {
    return font != NULL ? canvas_text_width(font, TITLE_PX, text) : (int32_t)strlen(text) * NO_FONT_CHAR;
}

struct canvas_rect menubar_title_box(const struct menubar *m, const struct canvas_font *font, uint32_t i) {
    int32_t x = m->x + 4;
    for (uint32_t k = 0; k < i && k < m->menus; k++) {
        x += text_width(font, m->menu[k].title) + 2 * TITLE_PAD;
    }
    return i < m->menus ? (struct canvas_rect){x, m->top, text_width(font, m->menu[i].title) + 2 * TITLE_PAD, MENUBAR_H}
                        : (struct canvas_rect){0, 0, 0, 0};
}

struct canvas_rect menubar_sheet_box(const struct menubar *m, const struct canvas_font *font) {
    const struct menubar_menu *menu = m->open >= 0 && (uint32_t)m->open < m->menus ? &m->menu[m->open] : NULL;
    struct canvas_rect title;
    int32_t w = SHEET_MIN_W;
    if (menu == NULL) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    for (uint32_t i = 0; i < menu->items && i < MENUBAR_ITEMS; i++) {
        int32_t wanted = text_width(font, menu->item[i]) + 2 * (SHEET_PAD + TITLE_PAD);
        w = wanted > w ? wanted : w;
    }
    title = menubar_title_box(m, font, (uint32_t)m->open);
    return (struct canvas_rect){title.x, m->top + MENUBAR_H, w, (int32_t)menu->items * MENUBAR_ROW + 2 * SHEET_PAD};
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The title at (x, y), or MENUBAR_NOTHING. */
static int32_t title_at(const struct menubar *m, const struct canvas_font *font, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < m->menus; i++) {
        if (inside(menubar_title_box(m, font, i), x, y)) {
            return (int32_t)i;
        }
    }
    return MENUBAR_NOTHING;
}

/* The open sheet's item at (x, y), or MENUBAR_NOTHING. */
static int32_t item_at(const struct menubar *m, const struct canvas_font *font, int32_t x, int32_t y) {
    struct canvas_rect sheet = menubar_sheet_box(m, font);
    int32_t row = inside(sheet, x, y) && y >= sheet.y + SHEET_PAD ? (y - sheet.y - SHEET_PAD) / MENUBAR_ROW : MENUBAR_NOTHING;
    return row >= 0 && (uint32_t)row < m->menu[m->open].items ? row : MENUBAR_NOTHING;
}

int32_t menubar_pointer(struct menubar *m, const struct canvas_font *font, int32_t x, int32_t y, bool pressed,
                        bool *changed, bool *taken) {
    int32_t title = title_at(m, font, x, y), was_open = m->open, was_lit = m->lit, choice = MENUBAR_NOTHING;
    int32_t item = m->open != MENUBAR_NOTHING ? item_at(m, font, x, y) : MENUBAR_NOTHING;
    *taken = pressed && (title != MENUBAR_NOTHING || was_open != MENUBAR_NOTHING);
    if (pressed && title != MENUBAR_NOTHING) {
        m->open = m->open == title ? MENUBAR_NOTHING : title;
    } else if (pressed && item != MENUBAR_NOTHING) {
        choice = MENUBAR_CHOICE(m->open, item);
        m->open = MENUBAR_NOTHING;
    } else if (pressed) {
        m->open = MENUBAR_NOTHING;
    } else if (m->open != MENUBAR_NOTHING && title != MENUBAR_NOTHING) {
        m->open = title; /* the pointer goes along the titles with a sheet down: the sheet follows */
    }
    m->lit = m->open != MENUBAR_NOTHING && m->open == was_open ? item : MENUBAR_NOTHING;
    *changed = m->open != was_open || m->lit != was_lit;
    return choice;
}

/* The open menu's sheet: a plate, the lit row picked out, the items' names. */
static void draw_the_sheet(struct canvas *c, const struct canvas_font *font, const struct menubar *m) {
    struct canvas_rect sheet = menubar_sheet_box(m, font);
    const struct menubar_menu *menu = &m->menu[m->open];
    canvas_round_rect(c, (struct canvas_rect){sheet.x - 1, sheet.y - 1, sheet.w + 2, sheet.h + 2}, 9, canvas_rgba(0, 0, 0, 40));
    canvas_round_rect(c, sheet, 8, look_field(250));
    for (uint32_t i = 0; i < menu->items && i < MENUBAR_ITEMS; i++) {
        struct canvas_rect row = {sheet.x + SHEET_PAD, sheet.y + SHEET_PAD + (int32_t)i * MENUBAR_ROW, sheet.w - 2 * SHEET_PAD, MENUBAR_ROW};
        bool lit = (int32_t)i == m->lit;
        if (lit) {
            canvas_round_rect(c, row, 6, canvas_rgba(60, 130, 220, 255));
        }
        if (font != NULL) {
            (void)canvas_text(c, font, row.x + TITLE_PAD, row.y + 19, TITLE_PX, menu->item[i], lit ? canvas_rgba(255, 255, 255, 255) : look_ink());
        }
    }
}

void menubar_draw(struct canvas *c, const struct canvas_font *font, const struct menubar *m) {
    canvas_fill(c, (struct canvas_rect){m->x, m->top, m->width, MENUBAR_H}, 0); /* the window's own glass */
    for (uint32_t i = 0; i < m->menus; i++) {
        struct canvas_rect t = menubar_title_box(m, font, i);
        if ((int32_t)i == m->open) {
            canvas_round_rect(c, (struct canvas_rect){t.x, t.y + 2, t.w, t.h - 4}, 6, look_field(220));
        }
        if (font != NULL) {
            (void)canvas_text(c, font, t.x + TITLE_PAD, t.y + 18, TITLE_PX, m->menu[i].title, look_ink());
        }
    }
    if (m->open >= 0 && (uint32_t)m->open < m->menus) {
        draw_the_sheet(c, font, m);
    }
}
