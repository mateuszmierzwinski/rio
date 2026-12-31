#include "menu.h"

#include <stddef.h>
#include <string.h>

#include "effects.h"
#include "icons.h"
#include "look.h"

#define BAND 28      /* the glossy band down the sheet's left side */
#define PAD 8
#define SEARCH_H 30
#define ROWS_TOP (PAD + SEARCH_H + PAD)
#define ROW 38
#define SEPARATOR 9  /* between the Menu's own programs and its submenus */
#define POWER_ROW 58 /* the foot: the power icons and their names under them */
#define POWER_COUNT 3
#define POWER_CELL ((MENU_WIDTH - BAND) / POWER_COUNT)
#define POWER_ICON 26
#define SUB_PAD 6

#define KEY_BACKSPACE 0xff08u /* X keysyms, as the input ring carries them */
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u

void menu_reset(struct menu *m) {
    memset(m, 0, sizeof *m);
    m->lit = m->power_lit = m->open = m->sub_lit = -1;
}

static bool searching(const struct menu *m) {
    return m->search[0] != '\0';
}

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Whether `name` holds `typed`, letters' case aside. */
static bool holds(const char *name, const char *typed) {
    size_t n = strlen(typed);
    for (; *name != '\0'; name++) {
        size_t i = 0;
        while (i < n && name[i] != '\0' && lower(name[i]) == lower(typed[i])) {
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

static bool listed(const struct menu_row *rows, uint32_t n, const char *label) {
    for (uint32_t i = 0; i < n; i++) {
        if (strcmp(rows[i].label, label) == 0) {
            return true;
        }
    }
    return false;
}

/* The programs among `e` that the search finds, each name once. */
static uint32_t found_among(const struct menu *m, const struct launch_entry *e, uint32_t count, struct menu_row *out,
                            uint32_t n, uint32_t room) {
    for (uint32_t i = 0; i < count && n < room; i++) {
        if (holds(e[i].label, m->search) && !listed(out, n, e[i].label)) {
            out[n++] = (struct menu_row){&e[i], -1, e[i].label, e[i].icon};
        }
    }
    return n;
}

static uint32_t found(const struct menu *m, struct menu_row *out, uint32_t room) {
    uint32_t count = 0, n;
    const struct launch_entry *e = launch_menu(&count);
    n = found_among(m, e, count, out, 0, room);
    for (int32_t c = 0; c < (int32_t)launch_categories(); c++) {
        e = launch_category((enum launch_category)c, &count);
        n = found_among(m, e, count, out, n, room);
    }
    return n;
}

uint32_t menu_rows(const struct menu *m, struct menu_row *out, uint32_t room) {
    uint32_t count = 0, n = 0;
    const struct launch_entry *e = launch_menu(&count);
    if (searching(m)) {
        return found(m, out, room);
    }
    for (uint32_t i = 0; i < count && n < room; i++) {
        out[n++] = (struct menu_row){&e[i], -1, e[i].label, e[i].icon};
    }
    for (int32_t c = 0; c < (int32_t)launch_categories() && n < room; c++) {
        out[n++] = (struct menu_row){NULL, c, launch_category_name((enum launch_category)c),
                                     launch_category_icon((enum launch_category)c)};
    }
    return n;
}

static uint32_t own_programs(void) {
    uint32_t count = 0;
    (void)launch_menu(&count);
    return count;
}

/* Row i's top in the sheet: the submenus stand a separator below the Menu's own programs. */
static int32_t row_top(const struct menu *m, uint32_t i) {
    return ROWS_TOP + (int32_t)i * ROW + (!searching(m) && i >= own_programs() ? SEPARATOR : 0);
}

/* Where the rows end and the foot begins; a search that finds nothing keeps one row's room to say so. */
static int32_t foot_top(const struct menu *m) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX);
    return n != 0u ? row_top(m, n - 1u) + ROW + PAD / 2 : ROWS_TOP + ROW + PAD / 2;
}

static struct canvas_rect on_screen(struct canvas_rect r, int32_t screen_height) {
    r.y = r.y + r.h > screen_height - 8 ? screen_height - 8 - r.h : r.y;
    r.y = r.y < 8 ? 8 : r.y;
    return r;
}

struct canvas_rect menu_place(const struct menu *m, struct canvas_rect tab_at, int32_t screen_height) {
    return on_screen((struct canvas_rect){tab_at.x + 8, tab_at.y + tab_at.h + 6, MENU_WIDTH, foot_top(m) + POWER_ROW},
                     screen_height);
}

/* The open submenu's row in the sheet, or -1. */
static int32_t open_row(const struct menu *m) {
    return m->open >= 0 && !searching(m) ? (int32_t)own_programs() + m->open : -1;
}

struct canvas_rect menu_sub_place(const struct menu *m, struct canvas_rect menu_at, int32_t screen_height) {
    uint32_t count = 0;
    int32_t row = open_row(m);
    if (row < 0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    (void)launch_category((enum launch_category)m->open, &count);
    return on_screen((struct canvas_rect){menu_at.x + menu_at.w - 6, menu_at.y + row_top(m, (uint32_t)row) - SUB_PAD,
                                          MENU_SUB_WIDTH, 2 * SUB_PAD + (int32_t)count * ROW},
                     screen_height);
}

/* The row at (x, y) of the sheet, or -1. */
static int32_t row_at(const struct menu *m, int32_t x, int32_t y) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX);
    for (uint32_t i = 0; i < n && x >= BAND && x < MENU_WIDTH; i++) {
        if (y >= row_top(m, i) && y < row_top(m, i) + ROW) {
            return (int32_t)i;
        }
    }
    return -1;
}

static int32_t power_at(const struct menu *m, int32_t x, int32_t y) {
    int32_t top = foot_top(m), i = x >= BAND ? (x - BAND) / POWER_CELL : -1;
    return y >= top && y < top + POWER_ROW && i >= 0 && i < POWER_COUNT ? i : -1;
}

/* The submenu that row `row` opens, or -1 for a program's row or none. */
static int32_t category_of(const struct menu *m, int32_t row) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX);
    return row >= 0 && (uint32_t)row < n ? rows[row].category : -1;
}

bool menu_point(struct menu *m, int32_t x, int32_t y) {
    struct menu was = *m;
    m->lit = row_at(m, x, y);
    m->power_lit = power_at(m, x, y);
    m->sub_lit = -1;
    if (m->lit >= 0) {
        m->open = category_of(m, m->lit); /* a program's row closes the open submenu */
    } else {
        m->lit = open_row(m); /* off the rows: the open submenu's row stays picked out */
    }
    return memcmp(&was, m, sizeof was) != 0;
}

bool menu_point_sub(struct menu *m, int32_t x, int32_t y) {
    struct menu was = *m;
    uint32_t count = 0;
    int32_t row = y >= SUB_PAD ? (y - SUB_PAD) / ROW : -1;
    (void)launch_category((enum launch_category)m->open, &count);
    m->sub_lit = x >= 0 && x < MENU_SUB_WIDTH && row >= 0 && row < (int32_t)count ? row : -1;
    m->lit = open_row(m);
    m->power_lit = -1;
    return memcmp(&was, m, sizeof was) != 0;
}

bool menu_point_away(struct menu *m) {
    struct menu was = *m;
    m->lit = open_row(m);
    m->power_lit = m->sub_lit = -1;
    return memcmp(&was, m, sizeof was) != 0;
}

static const struct launch_entry *sub_entry(const struct menu *m) {
    uint32_t count = 0;
    const struct launch_entry *e = launch_category((enum launch_category)m->open, &count);
    return m->open >= 0 && m->sub_lit >= 0 && (uint32_t)m->sub_lit < count ? &e[m->sub_lit] : NULL;
}

static const struct launch_entry *row_entry(const struct menu *m, int32_t row) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX);
    return row >= 0 && (uint32_t)row < n ? rows[row].entry : NULL;
}

const struct launch_entry *menu_pressed(const struct menu *m, bool on_sub) {
    uint32_t powers = 0;
    const struct launch_entry *p = launch_power(&powers);
    if (on_sub) {
        return sub_entry(m);
    }
    if (m->power_lit >= 0 && (uint32_t)m->power_lit < powers) {
        return &p[m->power_lit];
    }
    return row_entry(m, m->lit);
}

const struct launch_entry *menu_chosen(const struct menu *m) {
    if (sub_entry(m) != NULL) {
        return sub_entry(m);
    }
    return row_entry(m, m->lit >= 0 ? m->lit : (searching(m) ? 0 : -1));
}

/* A letter typed, or one taken back: the rows are other rows now. */
static enum menu_key_result edit_search(struct menu *m, uint32_t keysym) {
    size_t n = strlen(m->search);
    if (keysym == KEY_BACKSPACE && n == 0u) {
        return MENU_KEY_SPENT;
    }
    if (keysym == KEY_BACKSPACE) {
        m->search[n - 1u] = '\0';
    } else if (n + 1u < MENU_SEARCH_MAX) {
        m->search[n] = (char)keysym, m->search[n + 1u] = '\0';
    }
    m->open = m->sub_lit = m->power_lit = -1;
    m->lit = searching(m) ? 0 : -1;
    return MENU_KEY_CHANGED;
}

/* Up or Down: within the open submenu when one has a row picked out, else among the sheet's rows. */
static enum menu_key_result move(struct menu *m, int32_t by) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX), count = 0;
    (void)launch_category((enum launch_category)m->open, &count);
    if (m->open >= 0 && m->sub_lit >= 0 && count != 0u) {
        m->sub_lit = (m->sub_lit + by + (int32_t)count) % (int32_t)count;
        return MENU_KEY_CHANGED;
    }
    if (n == 0u) {
        return MENU_KEY_SPENT;
    }
    m->lit = m->lit < 0 ? (by > 0 ? 0 : (int32_t)n - 1) : (m->lit + by + (int32_t)n) % (int32_t)n;
    m->open = -1;
    return MENU_KEY_CHANGED;
}

/* Return or Right on what is picked out: a submenu opens with its first row, a program starts (Return only). */
static enum menu_key_result take(struct menu *m, bool start) {
    int32_t category = m->sub_lit < 0 ? category_of(m, m->lit) : -1;
    if (category >= 0) {
        m->open = category, m->sub_lit = 0;
        return MENU_KEY_CHANGED;
    }
    return start && menu_chosen(m) != NULL ? MENU_KEY_START : MENU_KEY_SPENT;
}

static enum menu_key_result leave(struct menu *m) {
    if (m->open >= 0) {
        m->lit = open_row(m), m->open = m->sub_lit = -1;
        return MENU_KEY_CHANGED;
    }
    if (searching(m)) {
        m->search[0] = '\0', m->lit = -1;
        return MENU_KEY_CHANGED;
    }
    return MENU_KEY_CLOSE;
}

enum menu_key_result menu_key(struct menu *m, uint32_t keysym) {
    switch (keysym) {
    case KEY_ESCAPE:
        return leave(m);
    case KEY_LEFT:
        return m->open >= 0 ? leave(m) : MENU_KEY_SPENT;
    case KEY_UP:
        return move(m, -1);
    case KEY_DOWN:
        return move(m, 1);
    case KEY_RIGHT:
        return take(m, false);
    case KEY_RETURN:
        return take(m, true);
    default:
        break;
    }
    if (keysym == KEY_BACKSPACE || (keysym >= 0x20u && keysym <= 0x7eu)) {
        return edit_search(m, keysym);
    }
    return MENU_KEY_NOT_OURS;
}

/* ── the pictures ────────────────────────────────────────────────────────── */

#define ACCENT canvas_rgba(47, 127, 208, 228)
#define WHITE canvas_rgba(255, 255, 255, 255)

/* What is picked out: a flat blue plate with a lighter upper half, as glass catches light. */
static void plate(struct canvas *s, struct canvas_rect r) {
    canvas_round_rect(s, r, 8, ACCENT);
    canvas_round_rect(s, (struct canvas_rect){r.x + 1, r.y + 1, r.w - 2, r.h / 2 - 1}, 7, canvas_rgba(255, 255, 255, 44));
}

/* The band down the left side: blue, lighter towards its top, a sheen along its left half, the system's name at its foot. */
static void draw_band(struct canvas *s, const struct canvas_font *font) {
    static const char *const letters[] = {"R", "I", "O"};
    for (int32_t y = 0; y < s->height; y++) {
        int32_t t = y * 255 / (s->height > 1 ? s->height - 1 : 1);
        canvas_fill(s, (struct canvas_rect){0, y, BAND, 1},
                    canvas_rgba((uint8_t)(86 - 62 * t / 255), (uint8_t)(160 - 82 * t / 255), (uint8_t)(232 - 72 * t / 255), 255));
    }
    canvas_fill_over(s, (struct canvas_rect){2, 0, BAND / 2 - 2, s->height}, canvas_rgba(255, 255, 255, 34));
    for (int32_t i = 0; font != NULL && i < 3; i++) {
        int32_t w = canvas_text_width(font, 14.0f, letters[i]);
        (void)canvas_text(s, font, (BAND - w) / 2, s->height - 52 + i * 18, 14.0f, letters[i], WHITE);
    }
}

/* The search field: a lens, then what was typed and a caret, or what the field is for. */
static void draw_search(struct canvas *s, const struct canvas_font *font, const struct menu *m) {
    struct canvas_rect f = {BAND + PAD, PAD, MENU_WIDTH - BAND - 2 * PAD, SEARCH_H};
    const float handle[6] = {(float)f.x + 18.5f, (float)f.y + 19.5f, (float)f.x + 20.5f, (float)f.y + 17.5f,
                             (float)f.x + 25.0f, (float)f.y + 23.0f};
    int32_t w = font != NULL ? canvas_text_width(font, 14.0f, m->search) : 0;
    canvas_round_rect(s, f, 9, look_field(235));
    canvas_round_rect(s, (struct canvas_rect){f.x + 9, f.y + 8, 13, 13}, 6, look_grey());
    canvas_round_rect(s, (struct canvas_rect){f.x + 11, f.y + 10, 9, 9}, 4, look_field(255));
    canvas_triangle(s, handle, look_grey());
    if (font != NULL) {
        (void)canvas_text(s, font, f.x + 32, f.y + 20, 14.0f, searching(m) ? m->search : "Search programs",
                          searching(m) ? look_ink() : look_grey());
    }
    canvas_fill(s, (struct canvas_rect){f.x + 33 + (searching(m) ? w : -4), f.y + 7, 1, 16}, look_ink());
}

/* One row at `y` from x `left` to the sheet's right edge: its plate when picked out, its icon, its name. */
static void draw_row(struct canvas *s, const struct canvas_font *font, const struct menu_row *r, int32_t left, int32_t y,
                     bool lit) {
    canvas_color ink = lit ? WHITE : look_ink();
    if (lit) {
        plate(s, (struct canvas_rect){left + 4, y + 2, s->width - left - 8, ROW - 4});
    }
    icon_draw(s, r->icon, left + 10, y + 7, 24);
    if (font != NULL) {
        (void)canvas_text(s, font, left + 44, y + 25, 15.0f, r->label, ink);
    }
    if (r->entry == NULL) { /* a submenu: an arrow at the row's end */
        const float arrow[6] = {(float)s->width - 20.0f, (float)y + 13.0f, (float)s->width - 20.0f, (float)y + 25.0f,
                                (float)s->width - 13.0f, (float)y + 19.0f};
        canvas_triangle(s, arrow, ink);
    }
}

static void line(struct canvas *s, int32_t y) {
    canvas_fill_over(s, (struct canvas_rect){BAND + 10, y, s->width - BAND - 20, 1}, canvas_rgba(128, 128, 128, 80));
}

/* The foot: the power icons spread over the sheet's width, each named under it. */
static void draw_power(struct canvas *s, const struct canvas_font *font, int32_t top, int32_t lit) {
    uint32_t count = 0;
    const struct launch_entry *power = launch_power(&count);
    line(s, top);
    for (int32_t i = 0; i < POWER_COUNT && (uint32_t)i < count; i++) {
        int32_t left = BAND + i * POWER_CELL, mid = left + POWER_CELL / 2;
        if (i == lit) {
            plate(s, (struct canvas_rect){left + 6, top + 4, POWER_CELL - 12, POWER_ROW - 8});
        }
        icon_draw(s, power[i].icon, mid - POWER_ICON / 2, top + 7, POWER_ICON);
        if (font != NULL) {
            int32_t w = canvas_text_width(font, 11.0f, power[i].label);
            (void)canvas_text(s, font, mid - w / 2, top + 47, 11.0f, power[i].label, i == lit ? WHITE : look_ink());
        }
    }
}

void menu_draw(struct canvas *surface, const struct canvas_font *font, const struct menu *m) {
    struct menu_row rows[MENU_ROWS_MAX];
    uint32_t n = menu_rows(m, rows, MENU_ROWS_MAX);
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(222));
    draw_band(surface, font);
    draw_search(surface, font, m);
    for (uint32_t i = 0; i < n; i++) {
        draw_row(surface, font, &rows[i], BAND, row_top(m, i), (int32_t)i == m->lit);
    }
    if (n == 0u && font != NULL) {
        (void)canvas_text(surface, font, BAND + 14, ROWS_TOP + 25, 14.0f, "No program of that name", look_grey());
    }
    if (!searching(m) && n > own_programs()) {
        line(surface, row_top(m, own_programs()) - SEPARATOR / 2 - 1);
    }
    draw_power(surface, font, foot_top(m), m->power_lit);
}

void menu_sub_draw(struct canvas *surface, const struct canvas_font *font, const struct menu *m) {
    uint32_t count = 0;
    const struct launch_entry *e = launch_category((enum launch_category)m->open, &count);
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(222));
    for (uint32_t i = 0; i < count; i++) {
        const struct menu_row row = {&e[i], -1, e[i].label, e[i].icon};
        draw_row(surface, font, &row, 0, SUB_PAD + (int32_t)i * ROW, (int32_t)i == m->sub_lit);
    }
}

struct canvas_rect menu_icon_place(uint32_t rows, int32_t x, int32_t y, int32_t screen_w, int32_t screen_h) {
    int32_t h = (int32_t)rows * ROW + 2 * SUB_PAD;
    x = x + MENU_ICON_WIDTH > screen_w ? screen_w - MENU_ICON_WIDTH : x;
    y = y + h > screen_h ? screen_h - h : y;
    return (struct canvas_rect){x < 0 ? 0 : x, y < 0 ? 0 : y, MENU_ICON_WIDTH, h};
}

int32_t menu_icon_row_at(uint32_t rows, int32_t x, int32_t y) {
    int32_t i = y >= SUB_PAD ? (y - SUB_PAD) / ROW : -1;
    return x >= 0 && x < MENU_ICON_WIDTH && i >= 0 && i < (int32_t)rows ? i : -1;
}

void menu_icon_draw(struct canvas *surface, const struct canvas_font *font, const struct launch_entry *rows,
                    uint32_t count, int32_t lit) {
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(222));
    for (uint32_t i = 0; i < count; i++) {
        bool opens_a_list = rows[i].argv[0] != NULL && strncmp(rows[i].argv[0], "sub:", 4) == 0;
        const struct menu_row row = {opens_a_list ? NULL : &rows[i], -1, rows[i].label, rows[i].icon}; /* no entry: an arrow */
        draw_row(surface, font, &row, 0, SUB_PAD + (int32_t)i * ROW, (int32_t)i == lit);
    }
}
