/* field — one line of words being typed into a box (the words to find, the
 * line to go to): its bytes and a caret, and what a key does to them. It
 * holds UTF-8 and never a control character; what does not fit is not
 * taken. Pure. */
#ifndef RIO_EDIT_FIELD_H
#define RIO_EDIT_FIELD_H

#include <stdbool.h>
#include <stdint.h>

#define FIELD_BYTES 256u /* with the NUL that always ends it */

struct field {
    char text[FIELD_BYTES];
    uint32_t n, caret; /* bytes; the caret between characters */
};

enum field_change { FIELD_AS_IT_WAS, FIELD_MOVED, FIELD_CHANGED };

/* The field's words made the first line of `text` (`n` bytes), cut where
 * the room ends or a control character stands; the caret after them. */
void field_set(struct field *f, const char *text, uint32_t n);

/* The same put in at the caret; false, nothing changed, when not all of that line fits. */
bool field_insert(struct field *f, const char *text, uint32_t n);

/* The character before the caret erased, or (`forward`) the one after; false when there is none. */
bool field_erase(struct field *f, bool forward);

/* What a key going down does: a character typed, BackSpace and Delete,
 * Left, Right, Home and End. Any other key leaves it as it was. */
enum field_change field_key(struct field *f, uint32_t keysym);

#endif
