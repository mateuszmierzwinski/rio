/* quokka: Quill, the tutor, drawn in code. A plump little quokka who sits
 * upright in a teal bow tie, with round ears, cream cheeks and the smile
 * quokkas are known for. Three faces: explaining (a pointer raised toward
 * the speech bubble), cheering (both paws up, eyes shut with joy, stars
 * about) and puzzled (head on one side, a paw at the chin, a question
 * mark). The figure is laid out in a box of QUOKKA_W by QUOKKA_H and
 * scaled into the place asked. Drawn with opaque colours over what is
 * there (shapes.h). */
#ifndef RIO_LOGO_QUOKKA_H
#define RIO_LOGO_QUOKKA_H

#include "canvas.h"
#include "tutor.h"

#define QUOKKA_W 140
#define QUOKKA_H 220

/* Quill with this face, as large as fits `box` and in its middle. */
void quokka_draw(struct canvas *c, struct canvas_rect box, enum tutor_face face);

#endif
