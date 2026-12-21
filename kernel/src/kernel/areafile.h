/* areafile — an area in a program's address space (plan K2.5): a file without
 * a name that the mapping holds, as for shared anonymous memory. The mapping
 * is shared by `fork`, never swapped, never copied, never executable; the area
 * lives while any of them does. */
#ifndef MINIKERN_KERNEL_AREAFILE_H
#define MINIKERN_KERNEL_AREAFILE_H

#include "core/area.h"
#include "kernel/file.h"

/* One more mapping of a, to be. KERR_NOSPC when it has as many as a frame's
 * count of holders can tell apart. */
int areafile_new(struct area *a, struct file **out);

/* The area a file is a mapping of, or NULL when it is no areafile. */
struct area *areafile_of(const struct file *f);

#endif
