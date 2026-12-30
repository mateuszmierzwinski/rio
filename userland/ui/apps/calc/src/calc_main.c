/* rio-calc — Calculator (plan E5.1: a calculator on the native toolkit).
 *
 * A display and a grid of keys. The keys are pressed with the pointer or
 * typed (the digits, . , + - * / %, Enter or = for the result, Escape for
 * Clear, BackSpace); Edit > Copy and Ctrl+C put the display's text on the
 * clipboard. The arithmetic is calc.c's, which knows no window.
 *
 *   rio-calc
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calc.h"
#include "canvas.h"
#include "clipboard.h"
#include "effects.h"
#include "look.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"

#define COLUMNS 4
#define ROWS 5
#define KEYS (COLUMNS * ROWS)
#define NO_KEY (-1)
#define PAD 12
#define GAP 8
#define KEY_W 58
#define KEY_H 44
#define DISPLAY_H 60
#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define WIN_W (2 * PAD + COLUMNS * KEY_W + (COLUMNS - 1) * GAP)
#define WIN_H (TOP + PAD + DISPLAY_H + PAD + ROWS * KEY_H + (ROWS - 1) * GAP + PAD)
#define DISPLAY_PX 30.0f /* the display's letters, made smaller for a text that is too wide */
#define SMALLEST_PX 12.0f
#define KEY_PX 18.0f
#define TYPED_KEY_MS 120 /* how long a key typed on the keyboard shows pressed */
#define IDLE_MS 1000
#define KEYSYM_CONTROL_L 0xffe3u
#define KEYSYM_CONTROL_R 0xffe4u

enum { ID_CLOSE = 1, ID_COPY };

struct key {
    const char *label;
    enum calc_key press;
};

/* The grid, row by row from the top. */
static const struct key keys[KEYS] = {
    {"C", CALC_CLEAR},        {"\u232b", CALC_BACKSPACE},  {"%", CALC_PERCENT},      {"\u00f7", CALC_DIVIDE},
    {"7", CALC_DIGIT_0 + 7},  {"8", CALC_DIGIT_0 + 8},     {"9", CALC_DIGIT_9},      {"\u00d7", CALC_MULTIPLY},
    {"4", CALC_DIGIT_0 + 4},  {"5", CALC_DIGIT_0 + 5},     {"6", CALC_DIGIT_0 + 6},  {"\u2212", CALC_SUBTRACT},
    {"1", CALC_DIGIT_0 + 1},  {"2", CALC_DIGIT_0 + 2},     {"3", CALC_DIGIT_0 + 3},  {"+", CALC_ADD},
    {"\u00b1", CALC_SIGN},    {"0", CALC_DIGIT_0},         {".", CALC_POINT},        {"=", CALC_EQUALS},
};

static struct ui_menu_item file_items[] = {{"Close", ID_CLOSE, false}};
static struct ui_menu_item edit_items[] = {{"Copy", ID_COPY, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 1}, {"Edit", edit_items, 1}};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct calc calc;
    struct clipboard_area *clip; /* NULL: Copy does nothing */
    uint32_t buttons;            /* the pointer's, at its last event */
    int32_t pressed;             /* the key drawn pressed, or NO_KEY */
    bool control;                /* a Control key is held */
    bool closing;
} s;

/* ── the window ────────────────────────────────────────────────────────── */

static struct canvas_rect display_box(void) {
    return (struct canvas_rect){PAD, TOP + PAD, WIN_W - 2 * PAD, DISPLAY_H};
}

static struct canvas_rect key_box(int32_t key) {
    return (struct canvas_rect){PAD + (key % COLUMNS) * (KEY_W + GAP), TOP + PAD + DISPLAY_H + PAD + (key / COLUMNS) * (KEY_H + GAP),
                                KEY_W, KEY_H};
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The key of the grid at a place in the window, or NO_KEY. */
static int32_t key_at(int32_t x, int32_t y) {
    for (int32_t k = 0; k < KEYS; k++) {
        if (inside(key_box(k), x, y)) {
            return k;
        }
    }
    return NO_KEY;
}

/* The key of the grid that presses this of the calculator's, or NO_KEY. */
static int32_t key_pressing(enum calc_key press) {
    for (int32_t k = 0; k < KEYS; k++) {
        if (keys[k].press == press) {
            return k;
        }
    }
    return NO_KEY;
}

/* The largest letters, from DISPLAY_PX down, at which the text is no wider than `room`. */
static float letters_fitting(const char *text, int32_t room) {
    float px = DISPLAY_PX;
    while (px > SMALLEST_PX && canvas_text_width(&s.font, px, text) > room) {
        px -= 2.0f;
    }
    return px;
}

/* The display: a field with the calculator's text at its right edge. */
static void draw_the_display(void) {
    struct canvas_rect box = display_box();
    const char *text = calc_text(&s.calc);
    float px = letters_fitting(text, box.w - 2 * PAD);
    canvas_round_rect(&s.win.canvas, box, 10, look_field(200));
    (void)canvas_text(&s.win.canvas, &s.font, box.x + box.w - PAD - canvas_text_width(&s.font, px, text), box.y + 41, px, text,
                      look_ink());
}

/* One key: a plate with its label in the middle, the digits' plates fuller
 * than the others'. Pressed, it is a full plate inside a line of the lesser
 * ink, its label a pixel lower. */
static void draw_a_key(int32_t key, bool pressed) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect box = key_box(key), plate = {box.x + 2, box.y + 2, box.w - 4, box.h - 4};
    const char *label = keys[key].label;
    bool digit = keys[key].press <= CALC_DIGIT_9 || keys[key].press == CALC_POINT;
    if (pressed) {
        canvas_round_rect(c, box, 8, look_grey());
        canvas_round_rect(c, plate, 6, look_field(255));
    } else {
        canvas_round_rect(c, box, 8, look_field(digit ? 210 : 130));
    }
    (void)canvas_text(c, &s.font, box.x + (box.w - canvas_text_width(&s.font, KEY_PX, label)) / 2, box.y + 29 + (pressed ? 1 : 0),
                      KEY_PX, label, look_ink());
}

/* Everything under the tab, the menu and its open list last, over the rest. */
static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIN_W, WIN_H - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        draw_the_display();
        for (int32_t k = 0; k < KEYS; k++) {
            draw_a_key(k, k == s.pressed);
        }
        ui_menu_draw(&s.menu, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── events ────────────────────────────────────────────────────────────── */

/* The display's text put on the clipboard, when there is one. */
static void copy_the_display(void) {
    const char *text = calc_text(&s.calc);
    if (s.clip != NULL) {
        clipboard_put(s.clip, text, (uint32_t)strlen(text));
    }
}

static void on_menu(uint32_t id) {
    if (id == ID_CLOSE) {
        s.closing = true;
    } else if (id == ID_COPY) {
        copy_the_display();
    }
}

/* The button let go: the key it went down on is pressed when it comes up
 * there too; moved off it first, nothing is. */
static void let_go_at(int32_t x, int32_t y) {
    if (s.pressed != NO_KEY && key_at(x, y) == s.pressed) {
        calc_press(&s.calc, keys[s.pressed].press);
    }
    s.pressed = NO_KEY;
    draw();
}

/* The pointer is the menu's first; what it did not take goes to the keys:
 * a key shows pressed while the button is down on it. */
static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, was_down = (s.buttons & 1u) != 0;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        on_menu(m.chosen);
    }
    if (m.taken || m.changed) {
        s.pressed = NO_KEY;
        draw();
    } else if (down && !was_down) {
        s.pressed = key_at(ev->x, ev->y);
        draw();
    } else if (!down && was_down) {
        let_go_at(ev->x, ev->y);
    }
}

/* A key of the keyboard going down. Escape shuts an open menu before it
 * clears anything; Ctrl+C copies; a key of the calculator is pressed, and
 * its key of the grid shows pressed for a moment (the_typed_key_comes_up). */
static void on_key_down(uint32_t keysym) {
    enum calc_key press = calc_key_of(keysym);
    if (ui_menu_is_open(&s.menu)) {
        if (keysym == 0xff1bu) { /* Escape */
            ui_menu_close(&s.menu);
            draw();
        }
        return;
    }
    if (s.control && (keysym == 'c' || keysym == 'C')) {
        copy_the_display();
    } else if (press != CALC_NO_KEY) {
        calc_press(&s.calc, press);
        s.pressed = key_pressing(press);
        draw();
    }
}

/* The keyboard: which Control keys are held is kept, a key going down is acted on. */
static void on_key(const struct window_event *ev) {
    if (ev->keysym == KEYSYM_CONTROL_L || ev->keysym == KEYSYM_CONTROL_R) {
        s.control = ev->down != 0;
    } else if (ev->down != 0) {
        on_key_down(ev->keysym);
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_LOOK) {
        draw(); /* light or dark changed */
    }
}

/* Whether a key shows pressed that no button holds down: one typed. */
static bool a_typed_key_shows(void) {
    return s.pressed != NO_KEY && (s.buttons & 1u) == 0;
}

/* Nothing came for a moment: a typed key that showed pressed comes up. */
static void the_typed_key_comes_up(void) {
    if (a_typed_key_shows()) {
        s.pressed = NO_KEY;
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, a_typed_key_shows() ? TYPED_KEY_MS : IDLE_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        } else {
            the_typed_key_comes_up();
        }
    }
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

int main(void) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-calc: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Calculator") != 0) {
        fprintf(stderr, "rio-calc: %s\n", strerror(errno));
        return 1;
    }
    s.pressed = NO_KEY;
    s.clip = clipboard_open(); /* none: Copy does nothing */
    calc_init(&s.calc);
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    draw();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
