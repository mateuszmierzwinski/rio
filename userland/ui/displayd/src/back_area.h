/* back_area — displayd's back buffer in a named area of the kernel's, so
 * that the GPU can draw straight into it (plan E2.16).
 *
 * The area `core.servers.display.back` (the areas policy gives it to
 * displayd) is mapped for the server's own reading; the kernel gives the
 * same pages to the GPU as a buffer of its kind (NAMEDAREA_IOC_GPU_PART),
 * and after the GPU drew, the part it drew is dropped from the processor's
 * caches (NAMEDAREA_IOC_FRESH) so that reading it reads what was drawn.
 * Nothing is copied between the two.
 *
 * **Once the GPU has it, no processor writes it**: a line still in a cache
 * would land over what the GPU drew. The buffer is given to the GPU at its
 * first frame, after the fade that a processor draws.
 */
#ifndef DISPLAYD_BACK_AREA_H
#define DISPLAYD_BACK_AREA_H

#include <stdbool.h>
#include <stdint.h>

#define BACK_AREA_NAME "core.servers.display.back"

struct back_area {
    int fd;        /* the area; -1: none */
    uint32_t *px;  /* its pixels, as the server sees them */
    uint64_t bytes;
};

/* Maps the area for `width` x `height` pixels. False when it is not there,
 * not displayd's or too small: the back buffer is ordinary memory then. */
bool back_area_open(struct back_area *b, int32_t width, int32_t height);

/* The area's pages as a buffer of the GPU's kind: a descriptor for the
 * renderer (the caller closes it), or -1. What a processor wrote so far is
 * in it. */
int back_area_for_gpu(const struct back_area *b);

/* `bytes` from `offset` were drawn by the GPU: read anew from memory. */
void back_area_fresh(const struct back_area *b, uint64_t offset, uint64_t bytes);

/* The same two requests on any named area's descriptor: a part of it (from
 * `offset`, which need not start a page: the part given starts at the page
 * and `*inside` says how far in the offset lies) as a buffer of the GPU's
 * kind, or -1; and a range written out of the caches and dropped from them,
 * which serves a processor about to read what the GPU drew and the GPU
 * about to read what a processor drew alike. */
int named_area_for_gpu(int fd, uint64_t offset, uint64_t bytes, uint64_t *inside);
void named_area_fresh(int fd, uint64_t offset, uint64_t bytes);

#endif
