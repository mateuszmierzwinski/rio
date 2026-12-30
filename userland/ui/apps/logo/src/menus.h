/* menus: the window's menu bar: File, Turtle, Lessons, View, Help. Each
 * item's number is the app's command (app.h), so a choice is carried out
 * by handing its number over. The marks beside the speed, the style, the
 * grid and the coordinates follow the app. */
#ifndef RIO_LOGO_MENUS_H
#define RIO_LOGO_MENUS_H

#include "app.h"
#include "text.h"
#include "ui_menu.h"

#define MENUS_TITLES 5u

/* The menu bar made ready under the window's tab. */
void menus_begin(struct ui_menu *menu, const struct canvas_font *font, int32_t top);

/* The marks set as the app is now. */
void menus_mark(const struct app *a);

#endif
