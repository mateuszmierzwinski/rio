/* rio-shot: Screenshot (Matt, 2026-12-30: "Add screenshot tool (snipping
 * tool) with delay/no delay, region, fullscreen, window", and "add ios-like
 * tools - annotation, drawing, labels adding (text)").
 *
 *   rio-shot                                    the tool's window
 *   rio-shot -take screen|region|window [-delay SECONDS] [-show]
 *                                               a picture, without the window first
 *
 * -delay is 0 to 60 whole seconds. -show opens the tool's window afterwards,
 * with the picture as a sheet to mark up. Without -show the new file's path
 * is printed. Ends with 0 when a picture was saved (or the window was
 * closed), 1 when something failed, 2 for a command line that is none, 3
 * when the marking was given up with Escape. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shotargs.h"
#include "take.h"
#include "text.h"
#include "tool.h"
#include "ui.h"

#define FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define FONT_BYTES_MAX (4L << 20)

enum { ENDED_WELL = 0, ENDED_FAILED = 1, ENDED_USAGE = 2, ENDED_CANCELLED = 3 };

static struct {
    struct ui ui;
    bool connected;
    struct canvas_font font;
    uint8_t *font_bytes;
    bool has_font;
    struct take taken;
} m;

static int usage(void) {
    fprintf(stderr, "Usage: rio-shot [-take screen|region|window [-delay SECONDS] [-show]]\n\n"
                    "Screenshot: takes a picture of the screen, a region of it or a window,\n"
                    "and marks it up. With no options, opens the tool's window.\n\n"
                    "  -take WHAT      take a picture without opening the window first\n"
                    "  -delay SECONDS  wait first, 0 to 60 (default 0)\n"
                    "  -show           open the window afterwards, with the picture\n");
    return ENDED_USAGE;
}

static bool load_font(void) {
    FILE *file = fopen(FONT, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < FONT_BYTES_MAX && fseek(file, 0, SEEK_SET) == 0 && (m.font_bytes = malloc((size_t)n)) != NULL &&
              fread(m.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&m.font, m.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok && canvas_font_is(&m.font, FONT);
}

/* The font and the connection to the desktop, for whatever opens a window. False, and said, when either is not to be had. */
static bool reach_the_desktop(void) {
    m.has_font = load_font();
    if (!m.has_font) {
        fprintf(stderr, "rio-shot: no font\n");
        return false;
    }
    if (ui_connect(&m.ui) != 0) {
        fprintf(stderr, "rio-shot: %s\n", strerror(errno));
        return false;
    }
    m.connected = true;
    return true;
}

/* The picture taken as the command line says; what came of it is said on the terminal. */
static enum take_result take_as_asked(const struct shot_args *args) {
    enum take_result result = take_picture(args, m.connected ? &m.ui : NULL, m.has_font ? &m.font : NULL, &m.taken);
    if (result == TAKE_SAVED) {
        printf("%s\n", m.taken.path);
    } else if (result == TAKE_FAILED) {
        fprintf(stderr, "rio-shot: %s: %s\n", m.taken.failed_at, strerror(errno));
    }
    return result;
}

/* The tool's window, with the picture just taken or the word that there is none. */
static int show_the_tool(const struct shot_args *args, const char *self, enum take_result result) {
    const struct tool_start start = {
        .ui = &m.ui, .font = &m.font, .self = self, .mode = args->mode, .delay = args->delay,
        .taken = args->take && result == TAKE_SAVED ? &m.taken : NULL,
        .note = !args->take ? NULL : result == TAKE_CANCELLED ? "Cancelled: no picture was taken" : m.taken.failed_at,
    };
    int ended = tool_run(&start);
    if (ended != 0) {
        fprintf(stderr, "rio-shot: %s\n", strerror(errno));
    }
    return ended;
}

int main(int argc, char **argv) {
    static const int ended_as[] = {[TAKE_SAVED] = ENDED_WELL, [TAKE_CANCELLED] = ENDED_CANCELLED, [TAKE_FAILED] = ENDED_FAILED};
    struct shot_args args;
    enum take_result result = TAKE_SAVED;
    int ended;
    if (!shot_args_parse(argc, argv, &args)) {
        return usage();
    }
    if ((!args.take || args.show || args.mode != SHOT_SCREEN) && !reach_the_desktop()) {
        return ENDED_FAILED;
    }
    if (args.take) {
        result = take_as_asked(&args);
    }
    ended = ended_as[result];
    if (!args.take || args.show) {
        ended = show_the_tool(&args, argc > 0 ? argv[0] : NULL, result);
    }
    if (m.connected) {
        ui_disconnect(&m.ui);
    }
    return ended;
}
