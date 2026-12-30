/* full: a window of libui's given the whole screen (window_proto.h's
 * REQ_FULLSCREEN). libui has no call for it yet, so the request is put
 * into the connection's ring here, the way ui.c puts its own; when libui
 * gains one, this file goes.
 *
 * The window must have said ui_window_resizable first. The desktop then
 * asks (EV_CONFIGURE) for the screen's width, and its height plus the rows
 * the window's tab stands on, which are then above the screen's top. */
#ifndef RIO_SHOT_FULL_H
#define RIO_SHOT_FULL_H

#include <stdbool.h>

#include "ui.h"

/* Asks for the whole screen (`on`), or for the window's own place back.
 * 0, or -1 with errno ETIMEDOUT when the ring stayed full. */
int full_request(struct ui *u, const struct ui_window *w, bool on);

#endif
