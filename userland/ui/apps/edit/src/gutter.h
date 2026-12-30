/* gutter — the column of line numbers at the text's left: how wide it is
 * for a text of so many lines, and a line's number as it is written. Pure. */
#ifndef RIO_EDIT_GUTTER_H
#define RIO_EDIT_GUTTER_H

#include <stdint.h>

#define GUTTER_DIGITS_MIN 2u /* room for at least so many: the gutter does not move at ten lines */
#define GUTTER_PAD 8         /* pixels left of the numbers and right of them, before the line that ends it */
#define GUTTER_NUMBER 12u    /* a number's room as text, with its end */

/* How many digits the last line's number has, at least GUTTER_DIGITS_MIN. */
uint32_t gutter_digits(uint32_t lines);

/* The gutter's width for a text of `lines` lines when a digit is `digit_width` pixels wide. */
int32_t gutter_width(uint32_t lines, float digit_width);

/* Line `index`'s number (from 1) as text into `out`: how many characters. */
uint32_t gutter_number(uint32_t index, char out[GUTTER_NUMBER]);

#endif
