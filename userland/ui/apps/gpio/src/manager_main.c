/* rio-gpio — the GPIO Manager (plan E5.24): a Lua program with init() and
 * loop(), written here and run on the header's pins as an Arduino sketch
 * is. The program is kept in ~/Sketches/sketch.lua and run by rio-sketch
 * as a program of its own, so one that goes wrong takes no window with it;
 * what it prints, and what stopped it, is the log under the editor. Run is
 * F5, Stop is Escape. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "canvas.h"
#include "effects.h"
#include "examples.h"
#include "keys.h"
#include "logbook.h"
#include "look.h"
#include "text.h"
#include "textarea.h"
#include "ui.h"
#include "ui_menu.h"

#define WIN_W 860
#define WIN_H 620
#define PAD 12
#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT)
#define BAR_H 40
#define BUTTON_W 92
#define LOG_H 150
#define LINE_H 20
#define TEXT_PX 15.0f
#define RUNNING_MS 100 /* how often a running sketch's words are looked for */
#define IDLE_MS 1000
#define RUNNER "/usr/bin/rio-sketch"
#define FOLDER_ROOM 200u
#define PATH_ROOM 256u

enum { ID_SAVE = 1, ID_CLOSE, ID_RUN, ID_STOP, ID_BLINK, ID_BUTTON, ID_SERIAL };

extern char **environ;

static struct ui_menu_item file_items[] = {{"Save", ID_SAVE, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item run_items[] = {{"Run  (F5)", ID_RUN, false}, {"Stop  (Esc)", ID_STOP, false}};
static struct ui_menu_item example_items[] = {{"Blink", ID_BLINK, false}, {"Button", ID_BUTTON, false}, {"Serial sender", ID_SERIAL, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 2}, {"Sketch", run_items, 2}, {"Examples", example_items, 3}};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct textarea text;
    struct logbook log;
    char path[PATH_ROOM];
    pid_t runner; /* 0: nothing runs */
    int words;    /* the runner's output, or -1 */
    uint32_t buttons;
    bool closing;
} s = {.words = -1};

/* ── where things are ──────────────────────────────────────────────── */

static struct canvas_rect bar_box(void) {
    return (struct canvas_rect){PAD, TOP + PAD / 2, WIN_W - 2 * PAD, BAR_H};
}

static struct canvas_rect button_box(uint32_t which) {
    return (struct canvas_rect){PAD + (int32_t)which * (BUTTON_W + PAD), TOP + PAD / 2 + 4, BUTTON_W, BAR_H - 8};
}

static struct canvas_rect editor_box(void) {
    int32_t top = TOP + PAD / 2 + BAR_H + PAD / 2;
    return (struct canvas_rect){PAD, top, WIN_W - 2 * PAD, WIN_H - top - LOG_H - 2 * PAD};
}

static struct canvas_rect log_box(void) {
    return (struct canvas_rect){PAD, WIN_H - LOG_H - PAD, WIN_W - 2 * PAD, LOG_H};
}

static uint32_t editor_rows(void) {
    return (uint32_t)((editor_box().h - PAD) / LINE_H);
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* ── drawing ───────────────────────────────────────────────────────── */

static void draw_a_button(uint32_t which, const char *label, bool lit) {
    struct canvas_rect box = button_box(which);
    canvas_round_rect(&s.win.canvas, box, 8, look_field(lit ? 255 : 150));
    (void)canvas_text(&s.win.canvas, &s.font, box.x + (box.w - canvas_text_width(&s.font, TEXT_PX, label)) / 2, box.y + 21, TEXT_PX,
                      label, look_ink());
}

static void draw_the_bar(void) {
    struct canvas_rect box = bar_box();
    const char *state = s.runner != 0 ? "Running: the pins are the sketch's" : (s.text.modified ? "Not saved" : "Stopped");
    draw_a_button(0, "Run", s.runner == 0);
    draw_a_button(1, "Stop", s.runner != 0);
    (void)canvas_text(&s.win.canvas, &s.font, box.x + 2 * (BUTTON_W + PAD) + PAD, box.y + 25, TEXT_PX, state, look_grey());
}

/* One line of the editor, and the caret when it stands on it. */
static void draw_a_line(uint32_t line, int32_t y, uint32_t caret_line, uint32_t caret_column) {
    char shown[256], before[256];
    uint32_t bytes = 0, at = textarea_line_at(&s.text, line, &bytes), column = 0, i = 0;
    struct canvas_rect box = editor_box();
    snprintf(shown, sizeof shown, "%.*s", (int)(bytes < sizeof shown - 1 ? bytes : sizeof shown - 1), s.text.text + at);
    (void)canvas_text(&s.win.canvas, &s.font, box.x + PAD, y, TEXT_PX, shown, look_ink());
    if (line != caret_line) {
        return;
    }
    while (shown[i] != '\0' && column < caret_column) {
        i += keys_utf8_length(shown[i]);
        column++;
    }
    snprintf(before, sizeof before, "%.*s", (int)i, shown);
    canvas_fill(&s.win.canvas, (struct canvas_rect){box.x + PAD + canvas_text_width(&s.font, TEXT_PX, before), y - 14, 2, 18}, look_ink());
}

static void draw_the_editor(void) {
    struct canvas_rect box = editor_box();
    uint32_t column = 0, caret_line = textarea_caret_line(&s.text, &column), lines = textarea_lines(&s.text);
    canvas_round_rect(&s.win.canvas, box, 10, look_field(215));
    for (uint32_t row = 0; row < editor_rows() && s.text.top + row < lines; row++) {
        draw_a_line(s.text.top + row, box.y + PAD + 12 + (int32_t)row * LINE_H, caret_line, column);
    }
}

static void draw_the_log(void) {
    struct canvas_rect box = log_box();
    uint32_t rows = (uint32_t)((box.h - PAD) / LINE_H);
    canvas_round_rect(&s.win.canvas, box, 10, look_field(120));
    for (uint32_t back = 0; back < rows; back++) {
        const struct logbook_line *line = logbook_recent(&s.log, back);
        if (line == NULL) {
            break;
        }
        (void)canvas_text(&s.win.canvas, &s.font, box.x + PAD, box.y + box.h - PAD - (int32_t)back * LINE_H, TEXT_PX, line->text,
                          line->kind == LOGBOOK_ERROR ? canvas_rgba(190, 40, 40, 255) : (line->kind == LOGBOOK_NOTE ? look_grey() : look_ink()));
    }
}

static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIN_W, WIN_H - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        draw_the_bar();
        draw_the_editor();
        draw_the_log();
        ui_menu_draw(&s.menu, &s.win.canvas);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── the sketch's file ─────────────────────────────────────────────── */

/* ~/Sketches/sketch.lua, its folder made when it is not there. */
static void find_the_file(void) {
    const char *home = getenv("HOME");
    char folder[FOLDER_ROOM];
    snprintf(folder, sizeof folder, "%.180s/Sketches", home != NULL && home[0] != '\0' ? home : "/root");
    (void)mkdir(folder, 0755);
    snprintf(s.path, sizeof s.path, "%s/sketch.lua", folder);
}

static void load_the_sketch(void) {
    static char text[TEXTAREA_BYTES + 1u];
    FILE *f = fopen(s.path, "r");
    size_t n = f != NULL ? fread(text, 1, TEXTAREA_BYTES, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    if (n == 0) {
        textarea_set(&s.text, EXAMPLE_BLINK, (uint32_t)strlen(EXAMPLE_BLINK));
    } else {
        textarea_set(&s.text, text, (uint32_t)n);
    }
}

static bool save_the_sketch(void) {
    FILE *f = fopen(s.path, "w");
    bool ok = f != NULL && fwrite(s.text.text, 1, s.text.n, f) == s.text.n;
    ok = (f == NULL || fclose(f) == 0) && ok;
    if (ok) {
        s.text.modified = false;
    } else {
        logbook_add(&s.log, LOGBOOK_ERROR, "The sketch could not be saved.");
    }
    return ok;
}

/* ── running it ────────────────────────────────────────────────────── */

/* The runner started with what it prints coming back through a pipe. */
static void start_the_runner(void) {
    char *argv[] = {RUNNER, s.path, NULL};
    posix_spawn_file_actions_t into_the_pipe;
    int ends[2];
    if (pipe(ends) != 0 || posix_spawn_file_actions_init(&into_the_pipe) != 0) {
        return;
    }
    (void)posix_spawn_file_actions_adddup2(&into_the_pipe, ends[1], STDOUT_FILENO);
    (void)posix_spawn_file_actions_adddup2(&into_the_pipe, ends[1], STDERR_FILENO);
    (void)posix_spawn_file_actions_addclose(&into_the_pipe, ends[0]);
    if (posix_spawn(&s.runner, RUNNER, &into_the_pipe, NULL, argv, environ) != 0) {
        s.runner = 0;
        close(ends[0]);
        logbook_add(&s.log, LOGBOOK_ERROR, "The sketch could not be started (" RUNNER ").");
    } else {
        s.words = ends[0];
        (void)fcntl(s.words, F_SETFL, O_NONBLOCK);
        logbook_add(&s.log, LOGBOOK_NOTE, "Running.");
    }
    (void)posix_spawn_file_actions_destroy(&into_the_pipe);
    close(ends[1]);
}

static void run_the_sketch(void) {
    if (s.runner == 0 && save_the_sketch()) {
        start_the_runner();
    }
}

static void stop_the_sketch(void) {
    if (s.runner != 0) {
        (void)kill(s.runner, SIGTERM);
    }
}

/* What the runner printed since the last look, into the log. True when
 * there was something. */
static bool take_its_words(void) {
    char words[512];
    ssize_t n = s.words >= 0 ? read(s.words, words, sizeof words - 1) : 0;
    if (n <= 0) {
        return false;
    }
    words[n] = '\0';
    logbook_add(&s.log, LOGBOOK_PRINTED, words);
    return true;
}

/* Whether the runner has gone, and what it ended with said in the log. */
static bool the_runner_went(void) {
    int status = 0;
    if (s.runner == 0 || waitpid(s.runner, &status, WNOHANG) != s.runner) {
        return false;
    }
    while (take_its_words()) {
    }
    close(s.words);
    s.words = -1;
    s.runner = 0;
    logbook_add(&s.log, WIFEXITED(status) && WEXITSTATUS(status) == 1 ? LOGBOOK_ERROR : LOGBOOK_NOTE,
                WIFEXITED(status) && WEXITSTATUS(status) == 1 ? "The sketch stopped on that fault." : "Stopped: the pins are inputs again.");
    return true;
}

/* ── what the person does ──────────────────────────────────────────── */

static void use_an_example(const char *text) {
    stop_the_sketch();
    textarea_set(&s.text, text, (uint32_t)strlen(text));
    s.text.modified = true;
}

static void on_menu(uint32_t id) {
    switch (id) {
    case ID_SAVE:
        (void)save_the_sketch();
        break;
    case ID_CLOSE:
        s.closing = true;
        break;
    case ID_RUN:
        run_the_sketch();
        break;
    case ID_STOP:
        stop_the_sketch();
        break;
    default:
        use_an_example(id == ID_BLINK ? EXAMPLE_BLINK : (id == ID_BUTTON ? EXAMPLE_BUTTON : EXAMPLE_SERIAL));
        break;
    }
}

/* A press in the editor puts the caret on that line, at its end. */
static void press_at(int32_t x, int32_t y) {
    struct canvas_rect box = editor_box();
    if (inside(button_box(0), x, y)) {
        run_the_sketch();
    } else if (inside(button_box(1), x, y)) {
        stop_the_sketch();
    } else if (inside(box, x, y)) {
        textarea_place(&s.text, s.text.top + (uint32_t)((y - box.y - PAD / 2) / LINE_H), 1000);
    }
}

static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, was_down = (s.buttons & 1u) != 0;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        on_menu(m.chosen);
    }
    if (!m.taken && down && !was_down) {
        press_at(ev->x, ev->y);
    }
    if (m.taken || m.changed || m.chosen != 0 || (down && !was_down)) {
        draw();
    }
}

static void on_key_down(uint32_t keysym) {
    char typed[5];
    if (ui_menu_is_open(&s.menu)) {
        if (keysym == KEY_ESCAPE) {
            ui_menu_close(&s.menu);
        }
    } else if (keysym == KEY_F5) {
        run_the_sketch();
    } else if (keysym == KEY_ESCAPE) {
        stop_the_sketch();
    } else if (textarea_key(&s.text, keysym, editor_rows()) == TEXTAREA_AS_IT_WAS && keys_text(keysym, typed) != 0) {
        (void)textarea_insert(&s.text, typed, (uint32_t)strlen(typed));
    }
    textarea_follow(&s.text, editor_rows());
    draw();
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY && ev->down != 0) {
        on_key_down(ev->keysym);
    } else if (ev->kind == EV_LOOK) {
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, s.runner != 0 ? RUNNING_MS : IDLE_MS);
        bool news = take_its_words();
        news = the_runner_went() || news;
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (news) {
            draw(); /* whatever else happened: the sketch said something, or went */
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
    (void)signal(SIGCHLD, SIG_DFL);
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-gpio: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "GPIO Manager") != 0) {
        fprintf(stderr, "rio-gpio: %s\n", strerror(errno));
        return 1;
    }
    find_the_file();
    load_the_sketch();
    logbook_add(&s.log, LOGBOOK_NOTE, "Write init() and loop(), then Run (F5). Stop is Escape. A pin is its GPIO number: GPIO44 is 44.");
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 3);
    draw();
    run();
    stop_the_sketch();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
