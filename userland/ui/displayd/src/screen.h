/* screen — displayd's screen on /dev/fb0 (plan E4.3): the frame mapped, a
 * damaged rectangle copied from the back buffer and flushed with
 * MINIKERN_FBIO_DIRTY, and the cursor on the display's overlay plane
 * (MINIKERN_FBIO_OVERLAY), where moving it costs no composition. */
#ifndef DISPLAYD_SCREEN_H
#define DISPLAYD_SCREEN_H

#include <stdbool.h>
#include <stddef.h>

#include "canvas.h"

#define SCREEN_CURSOR_SIDE 32

struct screen {
    int fd;
    struct canvas fb;
    size_t fb_bytes;
    uint32_t *overlay;  /* the overlay plane's picture area; NULL: no overlay plane */
    bool cursor_plane;  /* the display's own cursor plane (MINIKERN_FBIO_CURSOR_*) */
    bool no_cursor_plane; /* asked not to use it (displayd -P) */
    bool cursor_shown;
    int32_t cursor_x, cursor_y; /* where it was put last */
    int32_t tip_x, tip_y;       /* the pointer's place in the cursor's picture */
    bool overlay_shown; /* a window lifted onto the overlay plane */
    uint32_t overlay_w, overlay_h, overlay_stride;
};

/* 0, or -1 with errno: the device does not open, is not 32 bits a pixel, or
 * does not map. */
int screen_open(struct screen *s, const char *path);
void screen_close(struct screen *s);

/* The rectangle of `back` (screen-sized) onto the screen. */
void screen_show(struct screen *s, const struct canvas *back, struct canvas_rect r);

/* All of the frame was written by its owner (a mirror of what the display's own buffers show): told
 * to the kernel as changed, which is how whoever reads /dev/fb0 learns of it. */
void screen_told_all(struct screen *s);

/* The cursor's picture (32 x 32 premultiplied), and where its tip is: on the
 * display's cursor plane when it has one (moving it draws nothing), else on
 * the overlay plane. */
void screen_cursor_picture(struct screen *s, const uint32_t *picture, int32_t tip_x, int32_t tip_y);
void screen_cursor_at(struct screen *s, int32_t x, int32_t y);

/* A picture lifted onto the overlay plane at (x, y), as it is (the plane is
 * opaque): false when there is no free overlay plane (the cursor has it) or the
 * picture does not fit wholly on the screen there. Then moved, and taken down. */
bool screen_lift(struct screen *s, const struct canvas *from, struct canvas_rect r, int32_t x, int32_t y);
bool screen_lift_move(struct screen *s, int32_t x, int32_t y);
void screen_lift_drop(struct screen *s);

#endif
