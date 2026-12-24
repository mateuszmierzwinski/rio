/* panes — System Settings' views (Matt, 2026-12-23: a list of them on the
 * left with icons, the chosen one on the right). Each is a name, an icon, a
 * heading, and what it shows: a list of facts read from the running system
 * when the view is drawn (facts.h), and for the desktop's own view the
 * controls that change the desktop's settings. */
#ifndef RIO_SETTINGS_PANES_H
#define RIO_SETTINGS_PANES_H

#include "facts.h"
#include "icons.h"

struct pane {
    const char *name;  /* in the list */
    enum icon icon;
    const char *about; /* one line under the heading */
    uint32_t (*facts)(struct fact *out); /* fills up to FACTS_MAX; how many */
    bool controls;     /* the desktop's own settings: drawn and pressed by the program */
};

/* The views, top to bottom, and how many there are. */
const struct pane *panes(uint32_t *count);

#endif
