/* memfd — `memfd_create`: a file that is only memory, gone with its last
 * descriptor and mapping. Read, written, sized by `ftruncate`, and mapped
 * shared. A page is made at its first use.
 *
 * Less than Linux's, and refused rather than pretended: seals
 * (MFD_ALLOW_SEALING) and huge pages are EINVAL, a private mapping is what it
 * is for any object without a path, and a mapping must lie inside the file
 * when it is made. After a `ftruncate` to less, a mapping keeps the pages that
 * it has touched, where Linux answers the next touch with SIGBUS. */
#ifndef MINIKERN_KERNEL_MEMFD_H
#define MINIKERN_KERNEL_MEMFD_H

#include <stdint.h>

#define MEMFD_NAME_ROOM 250u /* its name and the NUL; a longer one is EINVAL */

/* The new descriptor. */
int memfd_open(uint32_t flags);

#endif
