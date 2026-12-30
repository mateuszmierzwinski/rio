/* span — a run of a line's bytes that is shown in one way. What `style`
 * says is its maker's: Markdown's marks together (markdown.h) or one class
 * of a language's words (syntax.h). */
#ifndef RIO_EDIT_SPAN_H
#define RIO_EDIT_SPAN_H

#include <stdint.h>

struct span {
    uint32_t start, end; /* bytes of the line: start up to, not with, end */
    uint8_t style;
};

#endif
