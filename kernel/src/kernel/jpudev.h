/* jpudev — a JPEG picture decoded by the JH7110's JPEG unit (plan K10.12;
 * Matt, 2026-12-29: "Use chip hardware for webcam"). The headers are read
 * here (core/jpeghdr), the unit is told what they say (core/jpuplan) and
 * given the compressed data, and it writes the picture as a plane of luma
 * and a plane of Cb and Cr side by side. One picture at a time. */
#ifndef MINIKERN_KERNEL_JPUDEV_H
#define MINIKERN_KERNEL_JPUDEV_H

#include <stdint.h>

#include "core/fdt.h"
#include "core/jpeghdr.h"

struct jpu_picture {
    uint32_t width, height;         /* the picture's own */
    uint32_t rows;                  /* rows the unit wrote: whole MCUs */
    uint32_t luma_stride, chroma_stride;
    uint32_t luma_bytes, chroma_bytes;
    enum jpeg_sampling sampling;
    const uint8_t *luma, *chroma;   /* in the unit's output memory: good until the next decode */
    uint64_t took_ns;
};

void jpudev_install(const struct fdt *fdt);

/* Decodes the JPEG in `bytes`. KERR_OK with `*out`; KERR_INVAL or KERR_NOSYS
 * from the headers; KERR_IO when the unit said error or ran out of data
 * (the picture is damaged); KERR_TIMEDOUT when it said nothing; KERR_NOMEM;
 * KERR_NODEV when the unit would not come on. */
int jpudev_decode(const uint8_t *bytes, uint32_t n, struct jpu_picture *out);

/* /proc/jpu: whether the unit is on, what it is, and what it has decoded. */
uint32_t jpudev_status(char *out, uint32_t room);

/* A small picture decoded and compared with what a software decoder gives:
 * said on the console (`minikern.jputest` runs it at boot). 0, or how it failed. */
int jpudev_selftest(void);

/* /proc/jputest: the same run at every read, and its outcome as the text. */
uint32_t jpudev_selftest_file(char *out, uint32_t room);

#endif
