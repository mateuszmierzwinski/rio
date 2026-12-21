/* proclabels — what a process is to the display, by the access it holds.
 *
 * Pure, so it is host-tested (E2.12, display-plan.md §10.2). The kernel
 * gathers the facts from a process's descriptors, mappings and sockets at
 * the moment it decides; this file only turns them into labels, says them,
 * and reads the one label a process sets for itself:
 *   display         the framebuffer or display device open or mapped for writing
 *   display-reader  open or mapped for reading only (vncd)
 *   listener        a listening socket
 *   desktop         the mark a desktop sets, which its children inherit
 */
#ifndef MINIKERN_CORE_PROCLABELS_H
#define MINIKERN_CORE_PROCLABELS_H

#include <stdbool.h>
#include <stdint.h>

#define PROCLABEL_DISPLAY 1u
#define PROCLABEL_DISPLAY_READER 2u
#define PROCLABEL_LISTENER 4u
#define PROCLABEL_DESKTOP 8u

/* What a process holds, as the kernel found it. */
struct proclabel_facts {
    bool display_written; /* a display open or mapped for writing */
    bool display_read;    /* a display open or mapped at all */
    bool listening;       /* a socket that listens */
    bool desktop;         /* the mark */
};

/* The labels the facts make. Write access makes `display` alone: a reader is
 * one who can only read. */
uint32_t proclabels_of(const struct proclabel_facts *facts);

/* Whether a process with these labels pauses when the monitor goes:
 * `display` or `desktop` (§10.1). A reader and a listener do not. */
bool proclabels_pause_on_unplug(uint32_t labels);

/* The labels, one a line, in the order above, into out (room bytes, the text
 * cut short rather than overrun). Returns the bytes written. */
uint32_t proclabels_format(uint32_t labels, char *out, uint32_t room);

/* A write to /proc/self/labels: "desktop" sets the mark, "-desktop" takes it
 * away; one trailing newline allowed. Anything else, or a label the kernel
 * reads from access, is refused: false. */
bool proclabels_parse_mark(const char *text, uint32_t n, bool *desktop);

#endif
