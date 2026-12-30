#include "layout.h"

#define MARGIN 10
#define BAR_TOP (LAYOUT_TOP + LAYOUT_MENU) /* under the menu bar */
#define BUTTONS_H 40
#define BUTTON_H 28
#define PATH_H 24
#define TITLES_H 24
#define FOOT_H 26
#define SIZE_W 96
#define DATE_W 150
#define KIND_W 84
#define SHEET_W 520
#define SHEET_BUTTON_W 140

static const int32_t button_widths[LAYOUT_BUTTONS] = {130, 110, 150};

struct layout layout_of(int32_t w, int32_t h) {
    return (struct layout){w < LAYOUT_W_MIN ? LAYOUT_W_MIN : w, h < LAYOUT_H_MIN ? LAYOUT_H_MIN : h};
}

bool layout_inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

struct canvas_rect layout_button(const struct layout *l, enum layout_button which) {
    int32_t x = MARGIN;
    (void)l;
    for (int32_t i = 0; i < (int32_t)which && i < LAYOUT_BUTTONS; i++) {
        x += button_widths[i] + 8;
    }
    return (struct canvas_rect){x, BAR_TOP + (BUTTONS_H - BUTTON_H) / 2, button_widths[which < LAYOUT_BUTTONS ? which : 0], BUTTON_H};
}

struct canvas_rect layout_path(const struct layout *l) {
    return (struct canvas_rect){MARGIN, BAR_TOP + BUTTONS_H, l->w - 2 * MARGIN, PATH_H};
}

struct canvas_rect layout_titles(const struct layout *l) {
    return (struct canvas_rect){MARGIN, BAR_TOP + BUTTONS_H + PATH_H, l->w - 2 * MARGIN, TITLES_H};
}

struct canvas_rect layout_foot(const struct layout *l) {
    return (struct canvas_rect){MARGIN, l->h - FOOT_H, l->w - 2 * MARGIN, FOOT_H};
}

struct canvas_rect layout_list(const struct layout *l) {
    struct canvas_rect titles = layout_titles(l);
    int32_t top = titles.y + titles.h;
    return (struct canvas_rect){MARGIN, top, l->w - 2 * MARGIN, l->h - FOOT_H - top};
}

struct canvas_rect layout_column(const struct layout *l, enum layout_column which) {
    struct canvas_rect titles = layout_titles(l);
    int32_t right = titles.x + titles.w, kind = right - KIND_W, date = kind - DATE_W, size = date - SIZE_W;
    switch (which) {
    case COLUMN_SIZE:
        return (struct canvas_rect){size, titles.y, SIZE_W, titles.h};
    case COLUMN_DATE:
        return (struct canvas_rect){date, titles.y, DATE_W, titles.h};
    case COLUMN_KIND:
        return (struct canvas_rect){kind, titles.y, KIND_W, titles.h};
    default:
        return (struct canvas_rect){titles.x, titles.y, size - titles.x, titles.h};
    }
}

int32_t layout_column_at(const struct layout *l, int32_t x, int32_t y) {
    for (int32_t i = 0; i < LAYOUT_COLUMNS; i++) {
        if (layout_inside(layout_column(l, (enum layout_column)i), x, y)) {
            return i;
        }
    }
    return -1;
}

int32_t layout_button_at(const struct layout *l, int32_t x, int32_t y) {
    for (int32_t i = 0; i < LAYOUT_BUTTONS; i++) {
        if (layout_inside(layout_button(l, (enum layout_button)i), x, y)) {
            return i;
        }
    }
    return -1;
}

int32_t layout_rows(const struct layout *l) {
    int32_t rows = layout_list(l).h / LAYOUT_ROW;
    return rows > 0 ? rows : 0;
}

int32_t layout_row_at(const struct layout *l, int32_t x, int32_t y, int32_t scroll) {
    struct canvas_rect list = layout_list(l);
    list.h = layout_rows(l) * LAYOUT_ROW;
    if (!layout_inside(list, x, y) || scroll < 0) {
        return -1;
    }
    return scroll + (y - list.y) / LAYOUT_ROW;
}

int32_t layout_scroll(const struct layout *l, int32_t rows, int32_t scroll) {
    int32_t last = rows - layout_rows(l);
    if (scroll > last) {
        scroll = last;
    }
    return scroll < 0 ? 0 : scroll;
}

int32_t layout_scroll_to(const struct layout *l, int32_t rows, int32_t scroll, int32_t row) {
    int32_t shown = layout_rows(l);
    if (row < scroll) {
        scroll = row;
    } else if (shown > 0 && row >= scroll + shown) {
        scroll = row - shown + 1;
    }
    return layout_scroll(l, rows, scroll);
}

struct canvas_rect layout_sheet(const struct layout *l, bool small) {
    int32_t h = LAYOUT_SHEET_LINES * LAYOUT_LINE + 76;
    if (small) {
        return (struct canvas_rect){0, LAYOUT_TOP, l->w, l->h - LAYOUT_TOP};
    }
    return (struct canvas_rect){(l->w - SHEET_W) / 2, LAYOUT_TOP + (l->h - LAYOUT_TOP - h) / 2, SHEET_W, h};
}

struct canvas_rect layout_sheet_button(struct canvas_rect sheet, int32_t which) {
    int32_t right = sheet.x + sheet.w - 16 - which * (SHEET_BUTTON_W + 10);
    return (struct canvas_rect){right - SHEET_BUTTON_W, sheet.y + sheet.h - BUTTON_H - 14, SHEET_BUTTON_W, BUTTON_H};
}

int32_t layout_sheet_button_at(struct canvas_rect sheet, int32_t count, int32_t x, int32_t y) {
    for (int32_t i = 0; i < count; i++) {
        if (layout_inside(layout_sheet_button(sheet, i), x, y)) {
            return i;
        }
    }
    return -1;
}
