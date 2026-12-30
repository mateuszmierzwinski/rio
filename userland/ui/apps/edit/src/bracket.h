/* bracket — the bracket that answers the one beside the caret: ( ) [ ] { }.
 * Brackets are counted as they stand in the text; that one is inside a
 * string or a comment is not known here. The search reaches
 * BRACKET_REACH bytes and no further, so a caret's step costs a bounded
 * amount whatever the text. Pure. */
#ifndef RIO_EDIT_BRACKET_H
#define RIO_EDIT_BRACKET_H

#include <stdbool.h>
#include <stdint.h>

#include "buffer.h"

#define BRACKET_REACH (64u << 10)

/* The bracket beside position `at` (the one after it, else the one before
 * it) in `*one`, and its partner in `*other`; false when no bracket is
 * there or its partner is not within reach. */
bool bracket_match(const struct buffer *b, uint32_t at, uint32_t *one, uint32_t *other);

#endif
