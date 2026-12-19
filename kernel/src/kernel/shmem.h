/* shmem — anonymous memory several processes share (plan B2.4).
 *
 * `mmap(MAP_SHARED | MAP_ANONYMOUS)` asks for pages a child sees after
 * `fork`. They belong to an object rather than to a process, so this is a
 * file with no name: the region holds the file, `map_page` answers with the
 * frame, and every process's mapping takes a share of it, exactly as for a
 * framebuffer. A page is allocated, zeroed, when it is first asked for, and
 * kept until the last mapping goes. */
#ifndef MINIKERN_KERNEL_SHMEM_H
#define MINIKERN_KERNEL_SHMEM_H

#include <stdint.h>

#include "kernel/file.h"

/* An object of `bytes` (rounded up to pages) into *out, with one reference
 * for the caller. KERR_NOMEM when it is too large or memory ran out. */
int shmem_new(uint64_t bytes, struct file **out);

#endif
