/* app_files — the image editor's files (app.h): a picture opened from the
 * editor's own .rimg, a PNG or a JPEG, and saved as .rimg (every layer) or
 * as PNG (what is seen, with its alpha); the file chosen with Files'
 * chooser, run as Paint and Sound Recorder run it. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "app.h"
#include "fileio.h"
#include "picture.h"
#include "pngout.h"
#include "rimg.h"

#define PICTURES "/root/Pictures"
#define CHOOSER "/usr/bin/rio-files"
#define OWN_ENDING ".rimg"
#define PNG_ENDING ".png"

/* ── opening ───────────────────────────────────────────────────────────── */

/* A decoded picture (premultiplied, given away) as a document of one layer. False with no memory. */
static bool document_of(struct canvas picture, struct document *d) {
    bool begun = doc_begin(d, picture.width, picture.height);
    for (size_t i = 0; begun && i < doc_pixels(d); i++) {
        picture.px[i] = layer_straight(picture.px[i]);
    }
    if (!begun) {
        free(picture.px);
        return false;
    }
    return doc_insert(d, 0, "Background", picture.px);
}

/* A file's bytes as a document: the editor's own kind, or a picture the desktop's reader takes. */
static bool decoded(const uint8_t *bytes, size_t n, struct document *d) {
    struct canvas picture = {0};
    enum rimg_error error;
    if (rimg_is(bytes, n)) {
        error = rimg_decode(bytes, n, d);
        app_note("%s", rimg_error_text(error));
        return error == RIMG_OK;
    }
    if (n > PICTURE_FILE_MAX || picture_decode_see_through(bytes, n, &picture) != 0) {
        app_note("Not a picture that can be opened.");
        return false;
    }
    if (!document_of(picture, d)) {
        app_note("No memory for the picture.");
        return false;
    }
    return true;
}

void app_open_path(const char *path) {
    struct document fresh;
    size_t n = 0;
    uint8_t *bytes = fileio_read(path, RIMG_FILE_MAX, &n);
    if (bytes == NULL) {
        app_note("%.40s: %s", app_leaf(path), errno == EFBIG ? "too large to open" : strerror(errno));
        return;
    }
    if (decoded(bytes, n, &fresh) && !app_adopt(&fresh, path)) {
        app_note("No memory for the picture.");
    }
    free(bytes);
}

/* ── saving ────────────────────────────────────────────────────────────── */

/* The document as the bytes of the kind of file `path` is named as: PNG of what is seen, else the editor's own. */
static uint8_t *encoded_for(const char *path, size_t *n) {
    if (!fileio_is_named(path, PNG_ENDING)) {
        return rimg_encode(&s.doc, n);
    }
    doc_composite(&s.doc, app_whole(), s.flat);
    return pngout_encode(s.flat, s.doc.width, s.doc.height, n);
}

/* The picture written to `path`; true when it was. */
static bool written_to(const char *path) {
    size_t n = 0;
    uint8_t *bytes = encoded_for(path, &n);
    bool written = bytes != NULL && fileio_write(path, bytes, n) == 0;
    if (bytes == NULL) {
        app_note("Not saved: no memory, or the picture is too large for the file.");
    } else if (!written) {
        app_note("Not saved: %s", strerror(errno));
    }
    free(bytes);
    return written;
}

/* The picture saved as `path`, which becomes its file. */
static void save_to(const char *path) {
    if (!written_to(path)) {
        return;
    }
    if (path != s.path) {
        snprintf(s.path, sizeof s.path, "%s", path);
    }
    s.changed = false;
    app_note(fileio_is_named(path, PNG_ENDING) ? "Saved as PNG: the layers are one in the file." : "Saved.");
}

/* ── Files' chooser ────────────────────────────────────────────────────── */

/* What comes out of `fd` until it ends, up to `room` - 1 bytes, as a string cut at its first line's end. */
static void read_a_line(int fd, char *line, size_t room) {
    size_t have = 0;
    ssize_t n;
    while (have + 1u < room && (n = read(fd, line + have, room - 1u - have)) > 0) {
        have += (size_t)n;
    }
    line[have] = '\0';
    line[strcspn(line, "\n")] = '\0';
}

/* The chooser run by itself with these arguments, no shell between, its output going into `to`. Its pid, or -1. */
static pid_t run_chooser(char *const argv[], int to[2]) {
    pid_t child = fork();
    if (child == 0) {
        (void)dup2(to[1], STDOUT_FILENO);
        close(to[0]), close(to[1]);
        execv(CHOOSER, argv);
        _exit(127);
    }
    return child;
}

/* **A file asked for with Files' chooser**: its one line of output is the
 * path. False when it was closed. The window waits for it and answers
 * nothing meanwhile; the keys held when it was asked are let go, because
 * their release went to the chooser. */
static bool chosen_by(char *const argv[], char *path, size_t room) {
    int ends[2];
    pid_t child;
    (void)mkdir(PICTURES, 0755);
    path[0] = '\0';
    if (pipe(ends) != 0) {
        return false;
    }
    child = run_chooser(argv, ends);
    close(ends[1]);
    if (child > 0) {
        read_a_line(ends[0], path, room);
        (void)waitpid(child, NULL, 0);
    }
    close(ends[0]);
    s.control = s.shift = false;
    return path[0] == '/';
}

/* Where to save, the chooser offering the picture's own name with `ending`,
 * or "picture" with it. The path chosen is given the ending when it has not
 * got it; one named .png stays so when the editor's own kind was offered
 * (saving as PNG is choosing that name). False when it was closed or the
 * name is too long. */
static bool ask_where_to_save(char *path, size_t room, const char *ending) {
    char name[256];
    char *argv[] = {CHOOSER, "-choose", "save", "-name", name, PICTURES, NULL};
    char *dot;
    bool ending_is_own = strcmp(ending, OWN_ENDING) == 0;
    snprintf(name, sizeof name, "%.240s", s.path[0] != '\0' ? app_leaf(s.path) : "picture");
    dot = strrchr(name, '.');
    if (dot != NULL && dot != name) {
        *dot = '\0';
    }
    (void)fileio_name(name, sizeof name, ending);
    if (!chosen_by(argv, path, room)) {
        return false;
    }
    if (!(ending_is_own && fileio_is_named(path, PNG_ENDING)) && !fileio_name(path, room, ending)) {
        app_note("Not saved: the name is too long.");
        return false;
    }
    return true;
}

void app_open(void) {
    char path[sizeof s.path];
    char *argv[] = {CHOOSER, "-choose", "open", PICTURES, NULL};
    if (chosen_by(argv, path, sizeof path)) {
        app_open_path(path);
    }
}

void app_save_as(void) {
    char path[sizeof s.path];
    if (ask_where_to_save(path, sizeof path, OWN_ENDING)) {
        save_to(path);
    }
}

void app_save(void) {
    if (fileio_is_named(s.path, OWN_ENDING) || fileio_is_named(s.path, PNG_ENDING)) {
        save_to(s.path);
    } else {
        app_save_as();
    }
}

/* What is seen written as a PNG file beside the picture's own, which stays its file. */
void app_export_png(void) {
    char path[sizeof s.path];
    if (ask_where_to_save(path, sizeof path, PNG_ENDING) && written_to(path)) {
        app_note("Exported.");
    }
}
