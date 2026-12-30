/* window_ask — two things the editor asks of the display server that libui
 * has no call for yet: another title for its window (the file's name, and
 * the mark of unsaved changes), and the pointer's shape over it (the text
 * beam over the text). Both are requests of the window protocol
 * (window_proto.h), put into the connection's ring as libui puts its own. */
#ifndef RIO_EDIT_WINDOW_ASK_H
#define RIO_EDIT_WINDOW_ASK_H

#include "ui.h"

/* The window's title made `title` (cut to the protocol's room). */
void window_ask_title(struct ui *u, const struct ui_window *w, const char *title);

/* The pointer's shape while it is over the window's content. */
void window_ask_pointer(struct ui *u, const struct ui_window *w, enum window_pointer shape);

#endif
