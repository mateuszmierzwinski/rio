/* screen: what rio-shot asks of the machine it runs on: the picture on the
 * screen, from /dev/fb0 as vncd reads it (a shared read-only mapping of
 * the device, its geometry checked first: fbgeom.h), and the windows'
 * places, from the display server (winlist.h).
 *
 * **The mouse pointer is not in the picture**: it is on a plane of the
 * display's own. With page flips the display server copies the shown
 * buffer into /dev/fb0 once a second, so the picture may be up to a second
 * old: whoever wants the screen as it is now waits that long first. */
#ifndef RIO_SHOT_SCREEN_H
#define RIO_SHOT_SCREEN_H

#include <stdint.h>

#include "canvas.h"

#define SCREEN_DEVICE "/dev/fb0"
#define SCREEN_STATUS "/run/displayd.status"
#define SCREEN_WINDOWS "/run/displayd.shot-windows"
#define SCREEN_SETTLE_MS 150 /* for the tool's own window to be gone from the screen before it is read */
#define SCREEN_ANSWER_MS 500  /* how long the display server has to write its windows */

/* The framebuffer device's picture, opaque (out->px from malloc). 0, or -1
 * with errno: the device's own, or EINVAL for a geometry that is refused
 * (not 32-bit XRGB, no size, a side over 8192). */
int screen_read(const char *device, struct canvas *out);

/* The visible windows on a width x height screen, the topmost first: the
 * server named in the status file is sent SIGWINCH, its list is waited for
 * (until it appears or changes, SCREEN_ANSWER_MS at the most), and read.
 * How many were put in `out`; 0 when there is no server to ask or no list. */
/* Asks the display server for a fresh screen in the device and a fresh list
 * of windows (SIGWINCH to the server named in the status file), and waits
 * for the list, which is written after the screen. False with nobody to ask. */
bool screen_refresh(const char *status_path, const char *list_path);

uint32_t screen_windows(const char *status_path, const char *list_path, int32_t width, int32_t height,
                        struct canvas_rect *out, uint32_t room);

#endif
