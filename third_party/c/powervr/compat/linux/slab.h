/* What Linux has in this file is not used by the files beside this directory, but for what it includes. */
#ifndef RIO_COMPAT_LINUX_SLAB_H
#define RIO_COMPAT_LINUX_SLAB_H

#include "linux/kernel.h"

void *memcpy(void *to, const void *from, size_t n);
void *memset(void *at, int c, size_t n);

#endif
