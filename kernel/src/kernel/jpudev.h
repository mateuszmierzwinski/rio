/* jpudev — a JPEG picture decoded by the JH7110's JPEG unit (plan K10.12;
 * Matt, 2026-12-29: "Use chip hardware for webcam"). The headers are read
 * here (core/jpeghdr), the unit is told what they say (core/jpuplan) and
 * given the compressed data, and it writes the picture as a plane of luma
 * and a plane of Cb and Cr side by side. One picture at a time. */
#ifndef MINIKERN_KERNEL_JPUDEV_H
#define MINIKERN_KERNEL_JPUDEV_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"
#include "core/jpeghdr.h"
#include "kernel/chardev.h"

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

/* The same for a file its caller puts into the unit's own stream memory,
 * which saves a copy of it: `jpudev_stage` gives room for `n` bytes there,
 * the caller fills it, and `jpudev_decode_staged` decodes what it put. */
#define JPUDEV_FILE_MAX (8u << 20)
int jpudev_stage(uint32_t n, uint8_t **at);
int jpudev_decode_staged(uint32_t n, struct jpu_picture *out);

/* From here on a picture is scaled down by the unit itself, by 2, 4 or 8
 * each way (`halvings` 1 to 3; 0: not at all). A picture too small for it
 * (under 128 each way) comes whole. */
void jpudev_set_scale(uint32_t halvings);

/* Whether the wait for the unit sleeps, letting others have the processor
 * and the kernel lock (a program's call does), or spins (the check at boot,
 * before there is anything to sleep in). */
void jpudev_wait_sleeping(bool sleeps);

/* /proc/jpu: whether the unit is on, what it is, and what it has decoded. */
uint32_t jpudev_status(char *out, uint32_t room);

/* /dev/jpeg-decoder, for programs: a JPEG written to it is decoded (the
 * write's answer is the file's length, or the refusal), JPEG_DECODER_INFO
 * says what came of it, and one read takes the picture: its luma, then its
 * Cb and Cr side by side. One program at a time has it open. */
#define JPEG_DECODER_INFO 0x80204a01u
#define JPEG_DECODER_SCALE 0x40044a02u /* a uint32_t: the unit scales by 2, 4 or 8 each way (1 to 3), or not (0) */
struct jpeg_decoder_info {
    uint32_t width, height; /* the picture's own */
    uint32_t rows;          /* rows written: whole MCUs, at least `height` */
    uint32_t luma_stride, chroma_stride;
    uint32_t luma_bytes, chroma_bytes;
    uint32_t sampling;      /* enum jpeg_sampling: 2 is 4:2:0, 3 is 4:2:2, 4 is 4:4:4 */
};
int jpudev_node_install(const struct device_owner *owner);

/* A small picture decoded and compared with what a software decoder gives:
 * said on the console (`minikern.jputest` runs it at boot). 0, or how it failed. */
int jpudev_selftest(void);

/* /proc/jputest: the same run at every read, and its outcome as the text. */
uint32_t jpudev_selftest_file(char *out, uint32_t room);

#endif
