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
    uint32_t *overlay; /* NULL: no overlay plane, no hardware cursor */
    bool cursor_shown;
    int32_t cursor_x, cursor_y; /* where it was put last */
};

/* 0, or -1 with errno: the device does not open, is not 32 bits a pixel, or
 * does not map. */
int screen_open(struct screen *s, const char *path);
void screen_close(struct screen *s);

/* The rectangle of `back` (screen-sized) onto the screen. */
void screen_show(struct screen *s, const struct canvas *back, struct canvas_rect r);

/* The cursor's picture (32 x 32 premultiplied), and where its tip is. */
void screen_cursor_picture(struct screen *s, const uint32_t *picture);
void screen_cursor_at(struct screen *s, int32_t x, int32_t y);

#endif
