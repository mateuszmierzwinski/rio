/* editor — a text being edited: the buffer, its history, the caret and the
 * selection (what lies between the anchor and the caret), and the things
 * done to them that need no page: typing, erasing, stepping by character
 * and word, selecting, undo. Moving by row or page needs the view and is
 * the window's; it tells the editor where the caret went (editor_go). Pure. */
#ifndef RIO_EDIT_EDITOR_H
#define RIO_EDIT_EDITOR_H

#include <stdbool.h>
#include <stdint.h>

#include "buffer.h"
#include "history.h"

struct editor {
    struct buffer text;
    struct history past;
    uint32_t caret, anchor; /* the selection is what lies between them; none when they are equal */
    bool erasing;           /* the last change erased one character: the next such one joins its group */
};

enum editor_motion { MOVE_LEFT, MOVE_RIGHT, MOVE_WORD_LEFT, MOVE_WORD_RIGHT, MOVE_TEXT_START, MOVE_TEXT_END, EDITOR_MOTIONS };

/* An editor holding `n` bytes of text (UTF-8, LF line ends), the caret at
 * the start, nothing to undo, not modified. False with no memory or a text
 * too long; nothing to free then. */
bool editor_init(struct editor *e, const char *text, uint32_t n);
void editor_free(struct editor *e);

/* The selection's ends in order; false (both the caret) when there is none. */
bool editor_selection(const struct editor *e, uint32_t *from, uint32_t *to);

/* Text typed at the caret, in place of the selection; typing joins into
 * words for undo. False when the text would grow too long (nothing changed). */
bool editor_type(struct editor *e, const char *text, uint32_t n);

/* Text put in at the caret, in place of the selection, as one step of its
 * own (a paste, a line end). False as editor_type. */
bool editor_put(struct editor *e, const char *text, uint32_t n);

/* The selection erased; with none, the character after the caret
 * (`forward`) or before it. False when there was nothing to erase. */
bool editor_erase(struct editor *e, bool forward);

/* Where a motion takes the caret. With a selection and `extend` false, left
 * and right go to the selection's ends. */
uint32_t editor_target(const struct editor *e, enum editor_motion motion, bool extend);

/* The caret put at `at` (moved to a character's boundary); `extend` keeps
 * the anchor, so that the selection reaches to the new place. */
void editor_go(struct editor *e, uint32_t at, bool extend);

void editor_select_all(struct editor *e);
void editor_select_word(struct editor *e, uint32_t at);

/* The selected text as bytes of the caller's to free, `*n` of them; NULL
 * with no selection or no memory. */
char *editor_selected(const struct editor *e, uint32_t *n);

/* The last change taken back or done again; false when there is none. */
bool editor_undo(struct editor *e);
bool editor_redo(struct editor *e);

/* The text is now what the file holds; whether it has changed since. */
void editor_saved(struct editor *e);
bool editor_modified(const struct editor *e);

#endif
