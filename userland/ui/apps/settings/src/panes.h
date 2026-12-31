/* panes — System Settings' views (Matt, 2026-12-23: a list of them on the
 * left with icons, the chosen one on the right). A view is a name, an icon,
 * a line about it, and its rows: controls filled from the running system
 * when the view is drawn, each a fact to read or something to set (a choice
 * from a list or from small pictures, a switch, a slider, a button, a text
 * field, a long list to pick from). A view with more rows than the window
 * holds is moved by the wheel, a row at a time. What a set control does is the
 * view's: the program only draws rows and tells the view which one changed.
 * A text field's value is what was typed, as it is: the view judges it. */
#ifndef RIO_SETTINGS_PANES_H
#define RIO_SETTINGS_PANES_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "facts.h"
#include "icons.h"
#include "pads.h"

#define CONTROLS_MAX 24u /* the Sound view: its five rows, an effect's eight parameters and their reset, the programs playing */
#define OPTIONS_MAX 12u
#define OPTION_TEXT 40u

enum control_kind {
    CONTROL_FACT,   /* label and value; a bar under it when share is not FACT_NO_SHARE */
    CONTROL_SELECT, /* one of option[], chosen */
    CONTROL_SWITCH, /* level 0 or 1 */
    CONTROL_SLIDER, /* level 0..100 */
    CONTROL_BUTTON, /* label is its face; value a line beside it */
    CONTROL_FIELD,  /* value is text the person may type over; set when Return is pressed */
    CONTROL_THUMBS, /* one of option[], chosen, each shown as its small picture thumb[] with its name */
    CONTROL_LIST,   /* item[0..items): a long list that scrolls; chosen is the one pressed */
    CONTROL_CHART,  /* part[0..parts): one bar divided among them, and each part named with its amount */
    CONTROL_PAD,    /* a game controller's picture (padview.h): what `pad` holds glows on it */
};

#define THUMB_W 144 /* a thumbnail's size: a screen's shape */
#define THUMB_H 81
#define LIST_NAME 96u

/* One line of a CONTROL_LIST: a folder to go into, or a thing to pick. */
struct list_item {
    char name[LIST_NAME];
    bool folder;
};

#define CHART_PARTS 6u
#define CHART_NAME 28u

/* One part of a chart's whole. `tone` picks its colour in the view. */
enum chart_tone { TONE_USED, TONE_CACHE, TONE_DIRTY, TONE_DEVICES, TONE_FREE };

struct chart_part {
    char name[CHART_NAME];
    char note[FACT_LABEL]; /* what the part is, said beside its amount */
    uint64_t amount;       /* bytes */
    enum chart_tone tone;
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
    bool live; /* SLIDER: set at every step of a drag, not only when it is let go */
    bool dragging; /* SLIDER, live: this is a step of a drag that goes on (the program's to say); the last one comes without */
    bool beside; /* SLIDER: a short row, the track beside its label and `value` said after it (a number with its unit) */
    const struct canvas *thumb[OPTIONS_MAX]; /* THUMBS: each option's picture (THUMB_W x THUMB_H), the view's; NULL: none to show */
    const struct list_item *item;            /* LIST: the lines, the view's */
    uint32_t items;
    struct chart_part part[CHART_PARTS]; /* CHART */
    uint32_t parts;
    const struct pad_state *pad; /* PAD: what the controller is doing, the view's */
    bool dim;    /* drawn grey and not to be pressed: what it sets is not there now (a card that is not plugged in) */
    bool secret; /* FIELD: a password; a mark is shown for each character typed */
    bool marked; /* LIST: line `chosen` is picked out (one past the last: none) */
    uint32_t lines;      /* LIST: how many lines are shown at once; 0: the usual nine */
    enum icon item_icon; /* LIST: the icon of a line that is no folder; ICON_NONE: a page */
};

struct pane {
    const char *name; /* in the list */
    enum icon icon;
    const char *about; /* one line under the heading */
    uint32_t (*fill)(struct control *out); /* up to CONTROLS_MAX rows; how many */
    /* A control was set by the person (c->chosen or c->level is the new
     * value; a button was pressed). NULL: the view has nothing to set. */
    void (*act)(const struct control *c);
    /* A slider shown `beside` moved under the pointer: its `value` said anew
     * for its level, while the rows stay as they are. NULL: none has one. */
    void (*say)(struct control *c);
};

/* The views, top to bottom, and how many there are. */
const struct pane *panes(uint32_t *count);

#define PANE_CONTROLLERS "Game Controllers" /* the view's name */

/* A game controller changed, came or went (the desktop's EV_PAD event): kept
 * for the Game Controllers view. */
void panes_pad(uint32_t n, const struct pad *p);

/* The network the Wi-Fi view opens on, chosen in its list (the panel's
 * Wi-Fi sheet opens System Settings on a network whose password is to be
 * typed). A name that may not be one is passed over. */
void panes_wifi_choose(const char *name);

/* The mixer: the volumes alone, for the small window the panel's sound icon
 * opens (`rio-settings mixer`). Not one of the views in the list. */
const struct pane *pane_mixer(void);

#endif
