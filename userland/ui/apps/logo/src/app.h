/* app: everything rio-logo is, but for its window: the program in the
 * editor, the command line and its log, the turtle and the machine that
 * moves it, the tutor, the stars. What a press, a key and a menu choice do
 * is decided here, and what cannot be done without the desktop (asking for
 * a file, closing) is handed back as a request to whoever owns the window.
 *
 * **A run never holds the window.** The machine (machine.h) is one that
 * can be put down and taken up: `app_tick` gives it a slice that is bounded
 * in time (a few milliseconds by the clock it was given), then comes back,
 * and the event loop looks at the pointer and the keys before the next
 * slice. Stop only has to not start another slice, so it always works, even
 * in `while (1) {}`. A thread with a stop flag would have needed the turtle
 * and its list shared under a lock, for no gain: the slices already keep
 * the window alive. */
#ifndef RIO_LOGO_APP_H
#define RIO_LOGO_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "cmdline.h"
#include "fieldview.h"
#include "figure.h"
#include "logbook.h"
#include "machine.h"
#include "program.h"
#include "progress.h"
#include "store.h"
#include "textarea.h"
#include "turtle.h"
#include "tutor.h"

enum app_speed { SPEED_STEP, SPEED_SLOW, SPEED_FAST, SPEED_AT_ONCE, SPEEDS };
enum app_focus { FOCUS_LINE, FOCUS_EDITOR };
enum app_card { CARD_NONE, CARD_LESSONS, CARD_HELP, CARD_QUESTION };

/* What the menu's items and the keys ask for. */
enum app_command {
    DO_NOTHING = 0,
    DO_NEW, DO_OPEN, DO_SAVE, DO_SAVE_AS, DO_SAVE_PICTURE, DO_QUIT,
    DO_RUN, DO_STOP, DO_CLEAR, DO_NEXT_STEP,
    DO_SPEED, /* and the three after it: step by step, slow, fast, at once */
    DO_LESSONS = DO_SPEED + SPEEDS, DO_FREE_PLAY, DO_NEXT_LESSON, DO_PREVIOUS_LESSON,
    DO_STYLE_CLASSIC, DO_STYLE_C, DO_GRID, DO_COORDINATES, DO_HELP,
    DO_COMMANDS
};

/* What the window's owner must do for the app. */
enum app_request {
    ASK_NOTHING,
    ASK_QUIT,         /* close the window */
    ASK_OPEN,         /* ask for a file, then `app_open` */
    ASK_SAVE_AS,      /* ask for a name, then `app_save_as` */
    ASK_SAVE_PICTURE, /* ask for a name, then `app_save_picture` */
};

/* What waits for the answer to the question card. */
enum app_pending { PENDING_NOTHING, PENDING_SAVE_OVER, PENDING_PICTURE_OVER, PENDING_EXAMPLE, PENDING_GALLERY, PENDING_NEW,
                   PENDING_OPEN, PENDING_QUIT };

struct app {
    enum logo_style style;
    struct textarea editor;
    struct cmdline line;
    struct logbook log;
    struct tutor tutor;
    struct progress progress;
    char progress_file[PROGRESS_PATH]; /* "" when there is no home to keep it in */
    char home[STORE_PATH];
    char path[STORE_PATH]; /* the program's file, or "" */

    struct turtle turtle;
    struct logo_program program;
    struct logo_machine machine;
    struct figure target; /* the figure of the lesson's task */
    bool has_target;

    enum app_speed speed;
    bool running;
    bool holding;           /* step by step: waiting for Next step */
    bool ran_from_editor;   /* the run in hand is the editor's program: its mistakes say their line */
    uint64_t resting_until; /* `wait`: no slice before this time */
    uint64_t (*clock)(void); /* milliseconds that only grow */

    /* The field: its picture, the frame the window copies (the picture with the turtle on it), and the turtle as it
     * is shown, which walks behind the real one at the slow speeds. */
    struct fieldview field;
    struct canvas frame;
    struct fieldview_pose shown, from, to;
    bool walking;
    uint64_t walk_began;
    uint32_t walk_ms;
    struct canvas_rect field_stale; /* the part of the field to show again */

    enum app_focus focus;
    enum app_card card;
    enum app_pending pending;
    uint32_t pending_index;
    char pending_path[STORE_PATH];
    char question[200];
    bool grid, coordinates;
    bool control; /* a Control key is held */
    bool stale;   /* the whole window must be drawn again */
};

/* The app ready: the stars read from under `home` (NULL: none are kept), the first lesson not yet solved open. False with no memory. */
bool app_begin(struct app *a, const char *home, uint64_t (*clock)(void));
void app_end(struct app *a);

/* A menu item chosen or a button's command given. */
enum app_request app_command(struct app *a, enum app_command command);

/* The pointer's button went down at a place of the window. */
enum app_request app_press(struct app *a, int32_t x, int32_t y);

/* A key went down or came up. */
enum app_request app_key(struct app *a, uint32_t keysym, bool down);

/* The run in hand carried on for one slice, the walking turtle moved on. */
void app_tick(struct app *a);

/* How long the event loop may wait for an event before the next tick, in milliseconds. */
int app_patience(const struct app *a);

/* A file was chosen to open: the program read, the style following the file's name. */
void app_open(struct app *a, const char *path);

/* A name was chosen to save the program under. A file already there is asked about first. */
void app_save_as(struct app *a, const char *path);

/* A name was chosen for the picture. */
void app_save_picture(struct app *a, const char *path);

/* The folder a chooser starts in, and the name it offers for the program. */
void app_folder(const struct app *a, char *folder, size_t room);
void app_offered_name(const struct app *a, char *name, size_t room);

/* The window's title: the program's name, a star when it has unsaved changes, and the program's own name. */
void app_window_title(const struct app *a, char *title, size_t room);

#endif
