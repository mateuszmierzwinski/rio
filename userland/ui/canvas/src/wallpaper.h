/* wallpaper — the desktop's wallpaper as pixels: RIO's own, drawn (a frosty
 * gradient with light and shade), or a picture somebody chose, filling the
 * screen; and for either its blurred copy, which windows' glass frosts.
 * displayd makes the screen's with it, System Settings its small previews. */
#ifndef RIO_CANVAS_WALLPAPER_H
#define RIO_CANVAS_WALLPAPER_H

#include <stdint.h>

#include "canvas.h"
#include "theme.h"

/* RIO's own wallpaper and its blurred copy, both width x height, made here
 * (free their px). 0, or -1 without memory. */
int wallpaper_own(int32_t width, int32_t height, struct canvas *wallpaper, struct canvas *blurred);

/* A live theme's wallpaper as it looks now (theme_look_at), and its blurred
 * copy, both width x height, made here (free their px): the sky, the sun or
 * the moon where it stands, the season's land, stars by night. 0, or -1
 * without memory. */
int wallpaper_live(const struct theme_look *look, int32_t width, int32_t height, struct canvas *wallpaper,
                   struct canvas *blurred);

/* The part of a picture pw x ph that fills a screen sw x sh without being
 * stretched: as much of it as has the screen's shape, from its middle. An
 * empty rectangle for a size that is none. */
struct canvas_rect wallpaper_cover(int32_t pw, int32_t ph, int32_t sw, int32_t sh);

/* A picture as the wallpaper, into two canvases of one size that exist
 * already: the picture filling it (wallpaper_cover), and its blurred copy.
 * -1 without memory (the canvases are then as they were). */
int wallpaper_from(const struct canvas *picture, struct canvas *wallpaper, struct canvas *blurred);

#endif
