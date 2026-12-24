/* memfd — `memfd_create`: a file that is only memory, gone with its last
 * descriptor and mapping. Read, written, sized by `ftruncate`, and mapped
 * shared. A page is made at its first use.
 *
 * **Seals** (`MFD_ALLOW_SEALING`, `MFD_NOEXEC_SEAL`; `fcntl` F_ADD_SEALS and
 * F_GET_SEALS), as Linux keeps them: F_SEAL_SEAL (no more seals), F_SEAL_SHRINK
 * and F_SEAL_GROW (the size, by ftruncate or by a write past the end: EPERM),
 * F_SEAL_EXEC (vacuous here: nothing runs a file without a path). A file made
 * without MFD_ALLOW_SEALING is born sealed with F_SEAL_SEAL. Wayland clients
 * seal their buffers' size, and libwayland's shm reads the seals.
 *
 * Less than Linux's, and refused rather than pretended: F_SEAL_WRITE and
 * F_SEAL_FUTURE_WRITE (EINVAL: they need the writable shared mappings counted,
 * which nothing here does yet), huge pages (EINVAL), a private mapping is what
 * it is for any object without a path, and a mapping must lie inside the file
 * when it is made. After a `ftruncate` to less, a mapping keeps the pages that
 * it has touched, where Linux answers the next touch with SIGBUS. */
#ifndef MINIKERN_KERNEL_MEMFD_H
#define MINIKERN_KERNEL_MEMFD_H

#include <stdint.h>

#define MEMFD_NAME_ROOM 250u /* its name and the NUL; a longer one is EINVAL */

#define F_ADD_SEALS 1033u /* F_LINUX_SPECIFIC_BASE + 9 */
#define F_GET_SEALS 1034u

struct file;

/* The new descriptor. */
int memfd_open(uint32_t flags);

/* Another description of the memory behind f, opened as `flags` say
 * (O_RDONLY, O_RDWR...; O_CLOEXEC, O_TRUNC): the new descriptor. This is what
 * opening /proc/self/fd/<n> gives for a memfd, and how a program hands
 * another a view it cannot write through: the read-only description refuses
 * writes, writable shared mappings, and new seals. KERR_NXIO when f is no
 * memfd. */
int memfd_reopen(struct file *f, uint32_t flags);

/* fcntl's F_ADD_SEALS and F_GET_SEALS on f: KERR_INVAL for a file that is no
 * memfd or a seal not kept here, KERR_PERM once F_SEAL_SEAL is set. */
int memfd_add_seals(struct file *f, uint64_t seals);
int memfd_get_seals(const struct file *f);

#endif
