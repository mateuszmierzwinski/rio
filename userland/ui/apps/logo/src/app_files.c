#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_parts.h"
#include "png.h"

static const char *leaf(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

void app_take_text(struct app *a, const char *text) {
    app_stop(a, false);
    textarea_set(&a->editor, text, (uint32_t)strlen(text));
    a->stale = true;
}

void app_folder(const struct app *a, char *folder, size_t room) {
    const char *slash = strrchr(a->path, '/');
    if (slash != NULL && slash > a->path && (size_t)(slash - a->path) < room) {
        memcpy(folder, a->path, (size_t)(slash - a->path));
        folder[slash - a->path] = '\0';
    } else if (!store_folder(a->home, folder, room)) {
        snprintf(folder, room, "%s", a->home[0] != '\0' ? a->home : "/");
    }
}

void app_offered_name(const struct app *a, char *name, size_t room) {
    if (a->path[0] != '\0') {
        snprintf(name, room, "%s", leaf(a->path));
    } else {
        snprintf(name, room, "my-program%s", store_suffix(a->style));
    }
}

void app_window_title(const struct app *a, char *title, size_t room) {
    snprintf(title, room, "%.24s%s%sLogo", a->path[0] != '\0' ? leaf(a->path) : "", a->editor.modified ? "*" : "",
             a->path[0] != '\0' || a->editor.modified ? " - " : "");
}

/* The style made the one a file's name says, with everything that follows from it. */
static void follow_style(struct app *a, enum logo_style style) {
    if (style != a->style) {
        a->style = style;
        tutor_restyle(&a->tutor, style);
        app_make_target(a);
    }
}

void app_open(struct app *a, const char *path) {
    static char text[LOGO_TEXT_MAX + 1u];
    uint32_t n = 0;
    enum store_result r = store_read(path, text, sizeof text, &n);
    if (r != STORE_OK) {
        app_note(a, LOGBOOK_ERROR, "Not opened: ", store_said(r));
        return;
    }
    follow_style(a, store_style_of(path));
    app_take_text(a, text);
    snprintf(a->path, sizeof a->path, "%s", path);
    a->focus = FOCUS_EDITOR;
    app_note(a, LOGBOOK_NOTE, "Opened ", leaf(path));
}

/* The program written to `path`. With `replace` a file that is there is written over; else it is asked about. */
static void write_program(struct app *a, const char *path, bool replace) {
    enum store_result r = store_write(path, a->editor.text, a->editor.n, replace);
    if (r == STORE_EXISTS) {
        snprintf(a->pending_path, sizeof a->pending_path, "%s", path);
        app_ask(a, PENDING_SAVE_OVER, "A file with this name is already there. Write over it?");
    } else if (r != STORE_OK) {
        app_note(a, LOGBOOK_ERROR, "Not saved: ", r == STORE_FAILED ? strerror(errno) : store_said(r));
    } else {
        if (path != a->path) {
            snprintf(a->path, sizeof a->path, "%s", path);
        }
        a->editor.modified = false;
        app_note(a, LOGBOOK_NOTE, "Saved as ", leaf(path));
    }
}

/* The name's ending made the style's own: the other style's ending cut off first, so that a file never says the wrong style. */
static bool end_as_the_style(const struct app *a, char *path, size_t room) {
    const char *other = store_suffix(a->style == STYLE_C ? STYLE_CLASSIC : STYLE_C);
    size_t n = strlen(path), m = strlen(other);
    if (store_style_of(path) != a->style && n > m && strcmp(path + n - m, other) == 0) {
        path[n - m] = '\0';
    }
    return store_add_suffix(path, room, store_suffix(a->style));
}

void app_save_as(struct app *a, const char *path) {
    char named[STORE_PATH];
    if (strlen(path) >= sizeof named - 8u) {
        app_note(a, LOGBOOK_ERROR, "Not saved: ", "the name is too long");
        return;
    }
    snprintf(named, sizeof named, "%s", path);
    if (!end_as_the_style(a, named, sizeof named)) {
        app_note(a, LOGBOOK_ERROR, "Not saved: ", "the name is too long");
        return;
    }
    write_program(a, named, false);
}

enum app_request app_save(struct app *a) {
    if (a->path[0] == '\0') {
        return ASK_SAVE_AS;
    }
    write_program(a, a->path, true);
    return ASK_NOTHING;
}

/* The field's picture written as a PNG file. */
static void write_picture(struct app *a, const char *path, bool replace) {
    size_t n = 0;
    uint8_t *file = png_encode(&a->field.picture, &n);
    enum store_result r = file != NULL ? store_write(path, file, n, replace) : STORE_FAILED;
    free(file);
    if (r == STORE_EXISTS) {
        snprintf(a->pending_path, sizeof a->pending_path, "%s", path);
        app_ask(a, PENDING_PICTURE_OVER, "A picture with this name is already there. Write over it?");
    } else if (r != STORE_OK) {
        app_note(a, LOGBOOK_ERROR, "Picture not saved: ", store_said(r));
    } else {
        app_note(a, LOGBOOK_NOTE, "Picture saved as ", leaf(path));
    }
}

void app_save_picture(struct app *a, const char *path) {
    char named[STORE_PATH];
    if (strlen(path) >= sizeof named - 8u) {
        app_note(a, LOGBOOK_ERROR, "Picture not saved: ", "the name is too long");
        return;
    }
    snprintf(named, sizeof named, "%s", path);
    (void)png_name(named, sizeof named);
    app_sync_field(a);
    write_picture(a, named, false);
}

void app_ask(struct app *a, enum app_pending pending, const char *question) {
    a->pending = pending;
    snprintf(a->question, sizeof a->question, "%s", question);
    a->card = CARD_QUESTION;
    a->stale = true;
}

/* The lesson's example put into the editor, the field cleared, and the example run. */
static void run_example(struct app *a) {
    const struct lesson *lesson = tutor_lesson(&a->tutor);
    if (lesson != NULL && lesson->in[a->style].example != NULL) {
        app_take_text(a, lesson->in[a->style].example);
        app_clear_field(a);
        app_run_editor(a);
    }
}

static void open_gallery(struct app *a, uint32_t index) {
    const struct gallery_piece *piece = lessons_gallery(index);
    if (piece != NULL) {
        app_take_text(a, piece->program[a->style]);
        a->path[0] = '\0';
        app_clear_field(a);
        app_run_editor(a);
    }
}

static void new_program(struct app *a) {
    app_take_text(a, "");
    a->path[0] = '\0';
    logo_program_reset(&a->program);
    app_clear_field(a);
    a->focus = FOCUS_EDITOR;
}

/* What was waiting for a yes carried out. What the window's owner must do next. */
static enum app_request carry_out_pending(struct app *a, enum app_pending pending) {
    switch (pending) {
    case PENDING_SAVE_OVER:
        write_program(a, a->pending_path, true);
        break;
    case PENDING_PICTURE_OVER:
        write_picture(a, a->pending_path, true);
        break;
    case PENDING_EXAMPLE:
        run_example(a);
        break;
    case PENDING_GALLERY:
        open_gallery(a, a->pending_index);
        break;
    case PENDING_NEW:
        new_program(a);
        break;
    default:
        return pending == PENDING_OPEN ? ASK_OPEN : pending == PENDING_QUIT ? ASK_QUIT : ASK_NOTHING;
    }
    return ASK_NOTHING;
}

enum app_request app_answer(struct app *a, bool yes) {
    enum app_pending pending = a->pending;
    a->pending = PENDING_NOTHING;
    a->card = CARD_NONE;
    a->stale = true;
    return yes ? carry_out_pending(a, pending) : ASK_NOTHING;
}
