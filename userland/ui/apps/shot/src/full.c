#include "full.h"

int full_request(struct ui *u, const struct ui_window *w, bool on) {
    return ui_window_fullscreen(u, w, on);
}
