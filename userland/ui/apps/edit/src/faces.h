/* faces — the editor's fonts: the three faces text is set in (style.h) and
 * the one the menu, the status line and the sheet use, loaded from the
 * system's fonts; and how wide a character is in a style, which the view
 * asks a great many times and is therefore kept: one table a face and size
 * for pairs of ASCII characters, made the first time that face and size is
 * measured. Anything past ASCII is asked of the font each time. */
#ifndef RIO_EDIT_FACES_H
#define RIO_EDIT_FACES_H

#include <stdbool.h>
#include <stdint.h>

#include "style.h"
#include "text.h"

struct faces {
    struct canvas_font font[FACES];
    uint8_t *bytes[FACES];
    struct canvas_font ui;
    uint8_t *ui_bytes;
    float *advance[FACES][STYLE_SIZES]; /* each NULL until first measured */
};

/* The fonts loaded from /usr/share/fonts; false, with the missing file's
 * path in `*missing`, when one cannot be. */
bool faces_load(struct faces *f, const char **missing);
void faces_free(struct faces *f);

/* The font a style is drawn in. */
const struct canvas_font *faces_font(const struct faces *f, struct style style);

/* A view_measure (view.h): `ctx` is the struct faces. How far the pen moves
 * over `cp` in the style when `next` follows it (0: nothing does). */
float faces_measure(void *ctx, struct style style, uint32_t cp, uint32_t next);

#endif
