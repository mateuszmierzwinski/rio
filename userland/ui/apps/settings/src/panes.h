/* panes — System Settings' views (Matt, 2026-12-23: a list of them on the
 * left with icons, the chosen one on the right). A view is a name, an icon,
 * a line about it, and its rows: controls filled from the running system
 * when the view is drawn, each a fact to read or something to set (a choice
 * from a list, a switch, a slider, a button). What a set control does is the
 * view's: the program only draws rows and tells the view which one changed.
 * A text field's value is what was typed, as it is: the view judges it. */
#ifndef RIO_SETTINGS_PANES_H
#define RIO_SETTINGS_PANES_H

#include <stdbool.h>
#include <stdint.h>

#include "facts.h"
#include "icons.h"

#define CONTROLS_MAX 12u
#define OPTIONS_MAX 12u
#define OPTION_TEXT 40u

enum control_kind {
    CONTROL_FACT,   /* label and value; a bar under it when share is not FACT_NO_SHARE */
    CONTROL_SELECT, /* one of option[], chosen */
    CONTROL_SWITCH, /* level 0 or 1 */
    CONTROL_SLIDER, /* level 0..100 */
    CONTROL_BUTTON, /* label is its face; value a line beside it */
    CONTROL_FIELD,  /* value is text the person may type over; set when Return is pressed */
};

struct control {
    enum control_kind kind;
    uint32_t id; /* the view's own name for it, told back in act */
    char label[FACT_LABEL];
    char value[FACT_VALUE];
    int32_t share;
    char option[OPTIONS_MAX][OPTION_TEXT];
    uint32_t options, chosen;
    int32_t level;
};

struct pane {
    const char *name; /* in the list */
    enum icon icon;
    const char *about; /* one line under the heading */
    uint32_t (*fill)(struct control *out); /* up to CONTROLS_MAX rows; how many */
    /* A control was set by the person (c->chosen or c->level is the new
     * value; a button was pressed). NULL: the view has nothing to set. */
    void (*act)(const struct control *c);
};

/* The views, top to bottom, and how many there are. */
const struct pane *panes(uint32_t *count);

#endif
