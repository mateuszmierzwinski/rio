/* labels — a process's labels, read from what it holds now (E2.12).
 *
 * The facts come from its descriptors (an open display, a listening socket),
 * its mappings (a display mapped shared, for writing or not) and its own
 * `desktop` mark; core/proclabels.h turns them into labels. Nothing is
 * cached: a label goes the moment the access it names does.
 */
#ifndef MINIKERN_KERNEL_LABELS_H
#define MINIKERN_KERNEL_LABELS_H

#include <stdint.h>

struct uproc;

/* PROCLABEL_* of p, 0 for NULL. */
uint32_t labels_of(const struct uproc *p);

/* A write to /proc/self/labels by the calling process: "desktop" or
 * "-desktop". Returns n, or KERR_INVAL for anything else. */
int32_t labels_mark_self(const char *text, uint32_t n);

#endif
