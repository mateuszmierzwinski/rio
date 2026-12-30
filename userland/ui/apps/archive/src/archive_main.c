/* rio-archive: Archives (Matt, 2026-12-30: "Zip/7zip/tar/bz/gz/xz/lzma
 * archive support"). Shows what an archive holds, extracts it, and makes
 * archives, by running libarchive's bsdtar and bsdcat as children; it
 * links no archive library itself.
 *
 *   rio-archive                          the window, empty
 *   rio-archive FILE                     the window, with that archive
 *   rio-archive -extract-here FILE       FILE extracted beside itself, with a small progress window
 *   rio-archive -compress KIND PATH...   an archive made beside the first PATH, the same way
 *
 * Ends with 0 when done, 1 when something failed, 2 for a command line
 * that is none, 3 when the work was cancelled. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "args.h"
#include "flow.h"
#include "outname.h"
#include "place.h"
#include "small.h"
#include "text.h"
#include "tools.h"
#include "ui.h"
#include "window.h"

#define FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define FONT_BYTES_MAX (4L << 20)
#define HOME_DEFAULT "/root"

enum { ENDED_WELL = 0, ENDED_FAILED = 1, ENDED_USAGE = 2 };

static struct {
    struct ui ui;
    bool connected;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct flow flow;
    char cwd[OUT_PATH_MAX];
    char file[OUT_PATH_MAX];   /* the archive named on the command line, from the root */
    char folder[OUT_PATH_MAX]; /* the folder the things to pack are in */
    char out[OUT_PATH_MAX];    /* the archive to make */
} m;

static int usage(void) {
    fprintf(stderr, "Usage: rio-archive [FILE]\n"
                    "       rio-archive -extract-here FILE\n"
                    "       rio-archive -compress KIND PATH...\n\n"
                    "Archives: shows what a zip, 7z or tar archive holds, extracts it, and makes\n"
                    "archives. With no options, opens the window.\n\n"
                    "  -extract-here FILE     extract FILE beside itself; nothing is written over\n"
                    "  -compress KIND PATH... make an archive of the paths, which share one folder;\n"
                    "                         KIND is zip, 7z, tar, tar.gz, tar.bz2, tar.xz or tar.lzma\n");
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

/* The font and the connection to the desktop. False, and said, when either is not to be had. */
static bool reach_the_desktop(void) {
    if (!load_font()) {
        fprintf(stderr, "rio-archive: no font\n");
        return false;
    }
    if (ui_connect(&m.ui) != 0) {
        fprintf(stderr, "rio-archive: no desktop: %s\n", strerror(errno));
        return false;
    }
    m.connected = true;
    return true;
}

/* The window, with the archive named on the command line when there was one. */
static int show_the_window(const struct args *args) {
    const char *home = getenv("HOME");
    const struct window_start start = {
        .ui = &m.ui, .font = &m.font, .flow = &m.flow, .open = args->mode == ARGS_OPEN ? m.file : NULL,
        .home = home != NULL && home[0] == '/' ? home : HOME_DEFAULT,
    };
    return reach_the_desktop() ? window_run(&start) : ENDED_FAILED;
}

/* A job done in the small window, or on the terminal when there is no desktop. */
static int do_the_job(const struct small_job *job) {
    bool desktop = reach_the_desktop();
    const struct small_start start = {.ui = desktop ? &m.ui : NULL, .font = &m.font, .flow = &m.flow, .job = job};
    return small_run(&start);
}

/* One path to pack made a path from the root with no slash at its end; its last name, or NULL when it cannot be packed. */
static const char *tidy_path(const char *given, char *path) {
    char whole[OUT_PATH_MAX], name[OUT_NAME_MAX];
    int made;
    if (!out_absolute(m.cwd, given, whole, sizeof whole) || !out_split(whole, m.folder, sizeof m.folder, name, sizeof name)) {
        return NULL;
    }
    made = snprintf(path, OUT_PATH_MAX, "%s%s%s", m.folder, strcmp(m.folder, "/") == 0 ? "" : "/", name);
    return made > 0 && made < (int)OUT_PATH_MAX ? strrchr(path, '/') + 1 : NULL;
}

/* The paths to pack tidied into `paths`, each one's name kept in `names`, and their one folder found.
 * False, and said, when one cannot be packed or they do not share a folder. */
static bool part_the_paths(const struct args *args, char **paths, const char **names) {
    for (int i = 0; i < args->paths; i++) {
        paths[i] = malloc(OUT_PATH_MAX);
        names[i] = paths[i] != NULL ? tidy_path(args->path[i], paths[i]) : NULL;
        if (names[i] == NULL) {
            fprintf(stderr, "rio-archive: %s cannot be packed\n", args->path[i]);
            return false;
        }
    }
    if (!out_same_folder((const char *const *)paths, (size_t)args->paths, m.folder, sizeof m.folder)) {
        fprintf(stderr, "rio-archive: the paths to pack must all be in one folder\n");
        return false;
    }
    return true;
}

/* -compress: the archive is named after the one thing packed, or "Archive" for several, numbered when taken. */
static int compress(const struct args *args) {
    size_t count = (size_t)args->paths;
    char **paths = calloc(count, sizeof *paths);
    const char **names = calloc(count, sizeof *names);
    int ended = ENDED_FAILED;
    if (paths != NULL && names != NULL && part_the_paths(args, paths, names)) {
        const struct small_job job = {.out = m.out, .folder = m.folder, .names = names, .count = count};
        if (place_free_path(m.folder, count == 1 ? names[0] : OUT_SEVERAL, args->suffix, m.out, sizeof m.out)) {
            ended = do_the_job(&job);
        } else {
            fprintf(stderr, "rio-archive: no free name for the archive in %s\n", m.folder);
        }
    }
    for (size_t i = 0; paths != NULL && i < count; i++) {
        free(paths[i]);
    }
    free(paths), free(names);
    return ended;
}

/* What the command line asks for, done; the program's exit code. */
static int do_as_asked(const struct args *args) {
    const struct small_job extraction = {.extract = m.file};
    if (args->file != NULL && !out_absolute(m.cwd, args->file, m.file, sizeof m.file)) {
        fprintf(stderr, "rio-archive: %s: the path is too long\n", args->file);
        return ENDED_FAILED;
    }
    switch (args->mode) {
    case ARGS_EXTRACT_HERE:
        return do_the_job(&extraction);
    case ARGS_COMPRESS:
        return compress(args);
    default:
        return show_the_window(args);
    }
}

int main(int argc, char **argv) {
    struct args args;
    int ended;
    if (!args_parse(argc, argv, &args)) {
        return usage();
    }
    (void)signal(SIGPIPE, SIG_IGN); /* a tool that ends early is an error to report, not this program's end */
    if (getcwd(m.cwd, sizeof m.cwd) == NULL) {
        m.cwd[0] = '\0';
    }
    flow_init(&m.flow, tools_path(getenv(TOOLS_BSDTAR_ENV), TOOLS_BSDTAR), tools_path(getenv(TOOLS_BSDCAT_ENV), TOOLS_BSDCAT));
    ended = do_as_asked(&args);
    if (m.connected) {
        ui_disconnect(&m.ui);
    }
    return ended;
}
