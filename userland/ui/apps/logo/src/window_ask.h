/* window_ask: the one thing rio-logo asks of the display server that libui
 * has no call for yet: another title for its window (the program's name,
 * and the mark of unsaved changes). It is a request of the window protocol
 * (window_proto.h), put into the connection's ring as libui puts its own. */
#ifndef RIO_LOGO_WINDOW_ASK_H
#define RIO_LOGO_WINDOW_ASK_H

#include "ui.h"

/* The window's title made `title` (cut to the protocol's room). */
void window_ask_title(struct ui *u, const struct ui_window *w, const char *title);

#endif
