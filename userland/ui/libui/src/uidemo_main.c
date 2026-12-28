/* uidemo — a program's window on RIO's desktop (plan E4.6): it connects
 * through libui, opens a window, and shows where the pointer is in it and what
 * was typed into it; its close button ends it. With -hang it draws once and
 * never reads an event again: the desktop must carry on regardless.
 *
 *   uidemo [-t title] [-hang] [-font file.ttf] */
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "effects.h"
#include "text.h"
#include "ui.h"

#define WIDTH 440
#define HEIGHT 240
#define TYPED_MAX 40

struct demo {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    char typed[TYPED_MAX + 1];
    int32_t px, py;
};

static struct demo d;

static bool load_font(const char *path) {
    FILE *f = fopen(path, "rb");
    long n = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(f, 0, SEEK_SET) == 0 && (d.font_bytes = malloc((size_t)n)) != NULL &&
              fread(d.font_bytes, 1, (size_t)n, f) == (size_t)n;
    if (f != NULL) {
        fclose(f);
    }
    return ok && canvas_font_load(&d.font, d.font_bytes, (size_t)n) == 0;
}

static void line(struct canvas *c, int32_t y, const char *text, canvas_color color) {
    if (d.font.info != NULL) {
        canvas_text(c, &d.font, 28, y, 18.0f, text, color);
    }
}

/* The content: a light veil, a heading, the pointer, what was typed. */
static void draw(void) {
    struct canvas *c = &d.win.canvas;
    struct canvas_rect content = {10, UI_CONTENT_TOP, c->width - 20, c->height - UI_CONTENT_TOP - 10};
    char text[96];
    do {
        ui_draw_begin(&d.ui, &d.win);
        canvas_fill(c, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP}, 0);
        canvas_round_rect(c, content, 10, canvas_rgba(255, 255, 255, 90));
        line(c, UI_CONTENT_TOP + 36, "A program's own window", 0xff182030u);
        snprintf(text, sizeof text, "Pointer: %d, %d", (int)d.px, (int)d.py);
        line(c, UI_CONTENT_TOP + 76, text, 0xff2a3a60u);
        snprintf(text, sizeof text, "Typed: %s", d.typed);
        line(c, UI_CONTENT_TOP + 112, text, 0xff2a3a60u);
    } while (!ui_draw_end(&d.ui, &d.win));
    ui_damage(&d.ui, &d.win, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP});
}

/* '+' grows the window, '-' shrinks it: a program resizing its own window. */
static bool resized(uint32_t keysym) {
    int32_t w = d.win.canvas.width + (keysym == '+' ? 120 : -120);
    int32_t h = d.win.canvas.height + (keysym == '+' ? 80 : -80);
    if ((keysym != '+' && keysym != '-') || w < 300 || h < 180 || w > 900 || h > 560) {
        return false;
    }
    if (ui_window_resize(&d.ui, &d.win, w, h) != 0) {
        fprintf(stderr, "uidemo: resize: %s\n", strerror(errno));
    }
    return true;
}

static void typed(uint32_t keysym) {
    size_t n = strlen(d.typed);
    if (resized(keysym)) {
        return;
    }
    if (keysym >= 0x20u && keysym < 0x7fu && n < TYPED_MAX) {
        d.typed[n] = (char)keysym, d.typed[n + 1] = '\0';
    } else if (keysym == 0xff08u && n > 0) {
        d.typed[n - 1] = '\0';
    }
}

/* Events until the close button, or the server goes. */
static void run(void) {
    struct window_event ev;
    for (;;) {
        int got = ui_next_event(&d.ui, &ev, 1000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER) {
            d.px = ev.x, d.py = ev.y;
            draw();
        } else if (got == 1 && ev.kind == EV_KEY && ev.down) {
            typed(ev.keysym);
            draw();
        }
    }
}

/* -hang: the window drawn, and never an event read again, until killed. */
static void hang_forever(void) {
    for (;;) {
        pause();
    }
}

int main(int argc, char **argv) {
    const char *title = "Hello from a program", *font = "/usr/share/fonts/go/Go-Regular.ttf";
    bool hang = false;
    int c;
    while ((c = getopt(argc, argv, "t:f:H")) != -1) {
        switch (c) {
        case 't': title = optarg; break;
        case 'f': font = optarg; break;
        case 'H': hang = true; break;
        default: fprintf(stderr, "usage: uidemo [-t title] [-f font.ttf] [-H (hang)]\n"); return 2;
        }
    }
    if (load_font(font)) {
        (void)canvas_font_is(&d.font, font);
    }
    if (ui_connect(&d.ui) != 0 || ui_window_open(&d.ui, &d.win, WIDTH, HEIGHT, title) != 0) {
        fprintf(stderr, "uidemo: %s\n", strerror(errno));
        return 1;
    }
    draw();
    printf("uidemo: window open%s\n", hang ? ", and hanging" : "");
    fflush(stdout);
    if (hang) {
        hang_forever();
    }
    run();
    ui_window_close(&d.ui, &d.win);
    ui_disconnect(&d.ui);
    printf("uidemo: closed\n");
    return 0;
}
