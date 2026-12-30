/* view_parts: what the view's own files share: the colours of the paper
 * cards, a button, words cut to a width, and the cards that lie over the
 * window (view_cards.c). */
#ifndef RIO_LOGO_VIEW_PARTS_H
#define RIO_LOGO_VIEW_PARTS_H

#include "view.h"

#define VIEW_PAPER 0xfffff8eau   /* the tutor's panel and the cards: warm paper */
#define VIEW_WHITE 0xffffffffu
#define VIEW_INK 0xff2b2622u     /* words on paper */
#define VIEW_SOFT 0xff8a8178u    /* lesser words on paper */
#define VIEW_ACCENT 0xff1fa39au  /* what is chosen */
#define VIEW_GO 0xff2f9e4fu      /* Run */
#define VIEW_HALT 0xffd2493au    /* Stop, mistakes */
#define VIEW_GOLD 0xfff5b921u    /* stars */
#define VIEW_PALE 0xffe9dfcdu    /* a star not earned, a button on paper */
#define VIEW_WORDS_PX 13.5f
#define VIEW_CODE_PX 13.0f

enum view_button_look { BUTTON_PLAIN, BUTTON_CHOSEN, BUTTON_DIM, BUTTON_GO, BUTTON_HALT };

/* A button with its words in the middle. */
void view_button(const struct view *v, struct canvas *c, struct canvas_rect box, const char *words, enum view_button_look look);

/* Words wrapped into `box` from its top, a line every LAYOUT_BUBBLE_ROW pixels, as many lines as fit. How many were drawn. */
uint32_t view_wrapped(const struct view *v, struct canvas *c, struct canvas_rect box, const char *words, canvas_color color);

/* Three stars in a row, the first `earned` of them gold. */
void view_stars(struct canvas *c, int32_t x, int32_t y, uint32_t earned);

/* The card that lies over the window, if any. */
void view_draw_card(const struct view *v, const struct app *a, struct canvas *window);

#endif
