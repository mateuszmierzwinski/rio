/* take: one picture taken, from the wait before it to the file on the
 * disk: the delay, the screen read once, for a region or a window the
 * marking on the frozen picture (pick.h), the cut, the new file. */
#ifndef RIO_SHOT_TAKE_H
#define RIO_SHOT_TAKE_H

#include <time.h>

#include "canvas.h"
#include "shotargs.h"
#include "shotname.h"
#include "text.h"
#include "ui.h"

enum take_result { TAKE_SAVED = 0, TAKE_CANCELLED, TAKE_FAILED };

struct take {
    struct canvas picture;    /* what was saved (px from malloc); none unless TAKE_SAVED */
    char path[SHOT_PATH_MAX]; /* the file this run made */
    struct tm when;           /* the local time it is named for */
    char folder[SHOT_PATH_MAX];
    const char *failed_at;    /* for TAKE_FAILED: what could not be done; errno says why */
};

/* The picture `args` asks for. `ui` is connected when the mode is not the
 * whole screen (it may be NULL for that one); `font` may be NULL. */
enum take_result take_picture(const struct shot_args *args, struct ui *ui, const struct canvas_font *font, struct take *out);

#endif
