/* app_parts: what the app's own files share with one another and nobody
 * else: the run (app_run.c), the files (app_files.c), the presses, keys and
 * commands (app.c). */
#ifndef RIO_LOGO_APP_PARTS_H
#define RIO_LOGO_APP_PARTS_H

#include "app.h"

/* A line for the log made of two pieces, and the window drawn again. */
void app_note(struct app *a, enum logbook_kind kind, const char *words, const char *more);

/* The run in hand given up. With `say`, the log says it was stopped. */
void app_stop(struct app *a, bool say);

/* The field wiped and the turtle put home with a fresh black pen. */
void app_clear_field(struct app *a);

/* The editor's program run from its beginning, with nothing remembered from before. */
void app_run_editor(struct app *a);

/* One line run, the words the editor's program teaches known to it. */
void app_run_line(struct app *a, const char *line);

/* The picture made to hold all the turtle drew, and the turtle shown where it really is. */
void app_sync_field(struct app *a);

/* The drawing checked against the lesson's task. Not `asked` for (after a run): only a right answer is told. */
void app_check(struct app *a, bool asked);

/* A lesson begun: its task's figure made, the field cleared. Past the course: free play. */
void app_open_lesson(struct app *a, uint32_t lesson);
void app_free_play(struct app *a);

/* The figure of the open lesson's task made anew (the style changed). */
void app_make_target(struct app *a);

/* A question put on the card; its answer carries out `pending`. */
void app_ask(struct app *a, enum app_pending pending, const char *question);

/* The answer to the question card. What the window's owner must do next. */
enum app_request app_answer(struct app *a, bool yes);

/* A program put into the editor as if it had been opened: not modified. */
void app_take_text(struct app *a, const char *text);

/* Save: to the program's file, or a name asked for when it has none. */
enum app_request app_save(struct app *a);

#endif
