/* pvr_uobj — structures of programs whose size the program says, as the powervr
 * driver's requests pass them: an older program's is shorter, a newer one's
 * longer. The rules and refusals are Linux's, but for a structure of over
 * 1 MiB, whose rest is not looked at: E2BIG. May sleep. */
#ifndef MINIKERN_KERNEL_PVR_UOBJ_H
#define MINIKERN_KERNEL_PVR_UOBJ_H

#include <stdint.h>

/* A list of them: `stride` is what the program takes for one's size. */
struct pvr_uobj_list {
    uint32_t stride, count;
    uint64_t array;
};

/* One of the program's, `theirs` bytes long, into `out`, `ours` long: what it
 * does not have is zero. KERR_INVAL when it is shorter than `least`, KERR_2BIG
 * when it has more, and that is not zero: it asks for what is not known here. */
int pvr_uobj_get(void *out, uint32_t ours, uint32_t least, uint64_t from, uint32_t theirs);

/* The other way; what the program's has beyond ours becomes zero. */
int pvr_uobj_put(uint64_t to, uint32_t theirs, const void *in, uint32_t ours, uint32_t least);

/* A whole list into an array of the caller's to kfree, NULL for an empty one.
 * KERR_NOMEM too for more than `most`. */
int pvr_uobj_get_list(void **out, const struct pvr_uobj_list *list, uint32_t ours, uint32_t least, uint32_t most);

/* `bytes` of a program's, to kfree. KERR_NOMEM too for more than 1 MiB. */
int pvr_uobj_copy(void **out, uint64_t from, uint32_t bytes);

#endif
