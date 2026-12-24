/* rio-terminal — the Terminal: a window (libui) showing the screen of a pty
 * the QuokkaOS shell runs on. Keys go down the pty as an xterm sends them;
 * what comes back draws on a vt (vt.h), whose changed rows are painted in Go
 * Mono, each glyph rasterised once and kept.
 *
 *   rio-terminal [-f font.ttf] [-e program [arguments]] */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "look.h"
#include "canvas.h"
#include "keys.h"
#include "text.h"
#include "ui.h"
#include "vt.h"

#define COLS 80 /* a new window's size, in characters */
#define ROWS 24
#define FONT_PX 15.0f
#define PAD 12 /* clear of the frame and its rounded corners */
#define GLYPHS 224u /* code points 32..255 */
#define PAPER UI_PAPER
#define COMMAND_MAX 8 /* the program and its arguments */
#define QUIET_POLLS 60u /* after this many polls with no output, poll slower */

#define DEFAULT_INK 16u

/* The sixteen colours on light paper. */
static const uint32_t palette[16] = {
    0xff1d2633u, 0xffc0392bu, 0xff1e8449u, 0xffa67c00u, 0xff2f6fc0u, 0xff8e44adu, 0xff148f9eu, 0xff5d6d7eu,
    0xff566573u, 0xffe74c3cu, 0xff27ae60u, 0xffd4a017u, 0xff3498dbu, 0xffaf7ac5u, 0xff17a2b8u, 0xff85929eu,
};

/* A colour by its number: the default ink, and "black", which is the ink's
 * colour on light paper, are whatever text is drawn in now (light on dark
 * glass); the rest read on both. */
static uint32_t colour(uint32_t index) {
    return index == 0 || index >= DEFAULT_INK ? look_ink() : palette[index];
}

static struct {
    struct ui ui;
    struct ui_window win;
    struct vt vt;
    struct canvas_font font;
    uint8_t *font_bytes;
    uint8_t *glyph; /* GLYPHS masks of cw x ch alpha */
    int32_t cw, ch, base;
    int32_t cols, rows; /* the screen now: the window's size in characters */
    int master;
    pid_t child;
    bool control; /* a Control key is held */
} t;

/* ── the font: each glyph drawn once ───────────────────────────────────── */

static bool load_font(const char *path) {
    FILE *f = fopen(path, "rb");
    long n = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(f, 0, SEEK_SET) == 0 && (t.font_bytes = malloc((size_t)n)) != NULL &&
              fread(t.font_bytes, 1, (size_t)n, f) == (size_t)n &&
              canvas_font_load(&t.font, t.font_bytes, (size_t)n) == 0;
    if (f != NULL) {
        fclose(f);
    }
    return ok;
}

/* Code point `code` (32..255) as UTF-8 into out (3 bytes). */
static void as_utf8(uint32_t code, char *out) {
    if (code < 0x80u) {
        out[0] = (char)code, out[1] = '\0';
    } else {
        out[0] = (char)(0xc0u | (code >> 6)), out[1] = (char)(0x80u | (code & 0x3fu)), out[2] = '\0';
    }
}

static bool make_glyphs(void) {
    size_t cell = (size_t)t.cw * (size_t)t.ch;
    uint32_t *px = calloc(cell, sizeof *px);
    struct canvas one = {px, t.cw, t.ch, t.cw};
    t.glyph = calloc(GLYPHS, cell);
    for (uint32_t g = 0; px != NULL && t.glyph != NULL && g < GLYPHS; g++) {
        char text[3];
        as_utf8(g + 32u, text);
        memset(px, 0, cell * sizeof *px);
        (void)canvas_text(&one, &t.font, 0, t.base, FONT_PX, text, 0xffffffffu);
        for (size_t i = 0; i < cell; i++) {
            t.glyph[g * cell + i] = (uint8_t)(px[i] >> 24);
        }
    }
    free(px);
    return t.glyph != NULL;
}

/* ── painting ──────────────────────────────────────────────────────────── */

/* A premultiplied colour at coverage a (0..255). */
static uint32_t at_coverage(uint32_t c, uint32_t a) {
    return (canvas_div255((c >> 24) * a) << 24) | (canvas_div255(((c >> 16) & 255u) * a) << 16) |
           (canvas_div255(((c >> 8) & 255u) * a) << 8) | canvas_div255((c & 255u) * a);
}

static void draw_glyph(struct canvas *c, int32_t x, int32_t y, uint8_t ch, uint32_t ink) {
    const uint8_t *mask = t.glyph + (size_t)(ch - 32u) * (size_t)t.cw * (size_t)t.ch;
    for (int32_t row = 0; row < t.ch; row++) {
        uint32_t *to = c->px + (size_t)(y + row) * (size_t)c->stride + (size_t)x;
        for (int32_t col = 0; col < t.cw; col++) {
            uint32_t a = mask[row * t.cw + col];
            if (a != 0) {
                to[col] = canvas_over(at_coverage(ink, a), to[col]);
            }
        }
    }
}

/* A cell's ink and paper: its colours, swapped when reversed or under the cursor. */
static void colours_of(const struct vt_cell *cell, bool cursor, uint32_t *ink, uint32_t *paper) {
    uint32_t fg = colour(cell->fg), bg = cell->bg < 16 ? colour(cell->bg) : PAPER;
    bool swap = ((cell->attr & VT_REVERSE) != 0) != cursor;
    *ink = swap ? (cell->bg < 16 ? bg : (look_dark() ? 0xff141c2cu : 0xfff4f6f8u)) : fg;
    *paper = swap ? fg : bg;
}

static void draw_cell(int32_t x, int32_t y) {
    const struct vt_cell *cell = &t.vt.cell[y][x];
    struct canvas *c = &t.win.canvas;
    struct canvas_rect r = {PAD + x * t.cw, UI_CONTENT_TOP + PAD + y * t.ch, t.cw, t.ch};
    uint32_t ink, paper;
    colours_of(cell, t.vt.cursor_shown && x == t.vt.x && y == t.vt.y, &ink, &paper);
    canvas_fill(c, r, paper);
    if (cell->ch > 32u) {
        draw_glyph(c, r.x, r.y, cell->ch, ink);
    }
    if ((cell->attr & VT_UNDERLINE) != 0) {
        canvas_fill(c, (struct canvas_rect){r.x, r.y + t.base + 2, t.cw, 1}, ink);
    }
}

/* The rows the screen says changed, painted and told to the server. */
static void repaint(void) {
    uint64_t dirty = vt_take_dirty(&t.vt);
    for (int32_t y = 0; y < t.rows; y++) {
        if ((dirty >> y) & 1u) {
            for (int32_t x = 0; x < t.cols; x++) {
                draw_cell(x, y);
            }
            ui_damage(&t.ui, &t.win, (struct canvas_rect){PAD, UI_CONTENT_TOP + PAD + y * t.ch, t.cols * t.cw, t.ch});
        }
    }
}

/* ── the pty and the shell on it ───────────────────────────────────────── */

/* The child: its own session on the pty's other end, then the program. */
static void become(const char *slave, char *const *command) {
    int s;
    (void)setsid();
    s = open(slave, O_RDWR);
    if (s < 0) {
        _exit(126);
    }
    (void)ioctl(s, TIOCSCTTY, 0);
    (void)dup2(s, 0), (void)dup2(s, 1), (void)dup2(s, 2);
    if (s > 2) {
        close(s);
    }
    (void)setenv("TERM", "xterm", 1);
    if (chdir(getenv("HOME") != NULL ? getenv("HOME") : "/root") != 0) {
        (void)chdir("/");
    }
    execv(command[0], command);
    _exit(127);
}

static bool start_shell(char *const *command) {
    struct winsize size = {ROWS, COLS, 0, 0};
    const char *slave;
    t.master = posix_openpt(O_RDWR | O_NOCTTY);
    if (t.master < 0 || grantpt(t.master) != 0 || unlockpt(t.master) != 0 || (slave = ptsname(t.master)) == NULL) {
        return false;
    }
    (void)ioctl(t.master, TIOCSWINSZ, &size);
    t.child = fork();
    if (t.child == 0) {
        become(slave, command);
    }
    return t.child > 0 && fcntl(t.master, F_SETFL, O_NONBLOCK) == 0;
}

/* What the shell wrote since the last look, onto the screen; the screen's
 * answers go back. How many bytes came, or -1 when the shell is gone. */
static int pump(void) {
    uint8_t buf[4096];
    char answer[VT_REPLY_MAX];
    int total = 0;
    for (int i = 0; i < 8; i++) {
        ssize_t n = read(t.master, buf, sizeof buf);
        uint32_t back;
        if (n <= 0) {
            return n < 0 && (errno == EAGAIN || errno == EINTR) ? total : (total > 0 ? total : -1);
        }
        vt_feed(&t.vt, buf, (uint32_t)n);
        back = vt_take_reply(&t.vt, answer, sizeof answer);
        if (back != 0 && write(t.master, answer, back) < 0) {
            return -1;
        }
        total += (int)n;
    }
    return total;
}

static void on_key(const struct window_event *ev) {
    char bytes[KEYS_BYTES_MAX];
    uint32_t n;
    if (ev->keysym == KEYSYM_CONTROL_L || ev->keysym == KEYSYM_CONTROL_R) {
        t.control = ev->down != 0;
        return;
    }
    n = ev->down != 0 ? keys_bytes(ev->keysym, t.control, bytes) : 0;
    if (n != 0 && write(t.master, bytes, n) < 0) {
        perror("rio-terminal: write");
    }
}

/* Until the window is closed, the server goes or the shell ends. */
/* The window's paper, all of it, and that told to the desktop. */
static void clear_window(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, t.win.canvas.width, t.win.canvas.height - UI_CONTENT_TOP};
    canvas_fill(&t.win.canvas, body, PAPER);
    ui_damage(&t.ui, &t.win, body);
}

/* The desktop asks for a window of that size (maximized, or put back): the
 * window takes it, the screen becomes as many characters as fit in it, and
 * the program on the pty is told (it gets SIGWINCH). Refused sizes change
 * nothing. */
static void take_size(int32_t width, int32_t height) {
    int32_t cols = (width - 2 * PAD) / t.cw, rows = (height - UI_CONTENT_TOP - 2 * PAD) / t.ch;
    struct winsize size;
    if (cols < 20 || rows < 4 || ui_window_resize(&t.ui, &t.win, width, height) != 0) {
        return;
    }
    vt_resize(&t.vt, cols, rows);
    t.cols = t.vt.cols, t.rows = t.vt.rows;
    size = (struct winsize){(unsigned short)t.rows, (unsigned short)t.cols, 0, 0};
    (void)ioctl(t.master, TIOCSWINSZ, &size);
    clear_window();
    repaint();
}

static void run(void) {
    struct window_event ev;
    uint32_t quiet = 0;
    for (;;) {
        int got = ui_next_event(&t.ui, &ev, quiet > QUIET_POLLS ? 40 : 8), came;
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_KEY) {
            on_key(&ev);
            quiet = 0;
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        } else if (got == 1 && ev.kind == EV_LOOK) {
            clear_window(); /* light or dark changed: every character in the new ink */
            repaint();
        }
        came = pump();
        if (came < 0 || waitpid(t.child, NULL, WNOHANG) == t.child) {
            t.child = 0;
            return;
        }
        quiet = came > 0 ? 0 : quiet + 1u;
        repaint();
    }
}

static bool open_window(void) {
    int32_t w = COLS * t.cw + 2 * PAD, h = UI_CONTENT_TOP + ROWS * t.ch + 2 * PAD;
    if (ui_connect(&t.ui) != 0 || ui_window_open(&t.ui, &t.win, w, h, "Terminal") != 0) {
        return false;
    }
    ui_window_resizable(&t.ui, &t.win);
    t.cols = COLS, t.rows = ROWS;
    clear_window();
    return true;
}

int main(int argc, char **argv) {
    static char shell[] = "/bin/sh";
    static char *command[COMMAND_MAX + 1] = {shell, NULL};
    const char *font = "/usr/share/fonts/go/Go-Mono.ttf";
    int c;
    while ((c = getopt(argc, argv, "f:e:")) != -1) {
        switch (c) {
        case 'f': font = optarg; break;
        case 'e': command[0] = optarg; break;
        default: fprintf(stderr, "usage: rio-terminal [-f font.ttf] [-e program [arguments]]\n"); return 2;
        }
    }
    for (int i = 1; i < COMMAND_MAX && optind < argc; i++) {
        command[i] = argv[optind++], command[i + 1] = NULL; /* the program's own arguments */
    }
    if (!load_font(font)) {
        fprintf(stderr, "rio-terminal: no font at %s\n", font);
        return 1;
    }
    t.cw = canvas_text_width(&t.font, FONT_PX, "M"), t.ch = (int32_t)(FONT_PX * 1.3f), t.base = (int32_t)FONT_PX;
    vt_init(&t.vt, COLS, ROWS);
    if (t.cw <= 0 || !make_glyphs() || !open_window() || !start_shell(command)) {
        fprintf(stderr, "rio-terminal: %s\n", strerror(errno));
        return 1;
    }
    run();
    if (t.child > 0) {
        (void)kill(t.child, SIGHUP);
    }
    ui_window_close(&t.ui, &t.win);
    ui_disconnect(&t.ui);
    return 0;
}
