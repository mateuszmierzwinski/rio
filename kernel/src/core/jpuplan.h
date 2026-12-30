/* jpuplan — what the JH7110's JPEG unit (Chips&Media CODAJ12) is told for
 * one picture, worked out from the picture's headers (plan K10.12). The unit
 * decodes only the compressed data, from a bit position it is given: the
 * sizes, the sampling, the tables and the stream's place are programmed by
 * the driver, and this is where they are computed. Pure and host-tested;
 * the register interface is from reading the vendor's published sources,
 * none of which is copied. */
#ifndef MINIKERN_CORE_JPUPLAN_H
#define MINIKERN_CORE_JPUPLAN_H

#include <stdbool.h>
#include <stdint.h>

#include "core/jpeghdr.h"

#define JPU_PAGE 256u          /* the unit fetches the stream a page at a time */
#define JPU_STREAM_SLACK 512u  /* room after a picture's last page: the unit reads a page ahead */
#define JPU_HUFF_LENGTHS 16u

struct jpu_plan {
    uint32_t pic_ctrl;   /* the Huffman tables each component uses, and "tables are loaded" */
    uint32_t pic_size;   /* the size rounded up to whole MCUs: width in the upper half */
    uint32_t mcu_info;   /* blocks in an MCU, components, each one's sampling */
    uint32_t op_info;    /* bus requests a picture row group */
    uint32_t dpb_config; /* the output's layout: luma, then Cb and Cr interleaved */
    uint32_t restart_interval;
    uint32_t scl_info;   /* the unit's own scaling down: off, or by 2, 4 or 8 each way */
    uint32_t width, height;             /* as the unit writes them: whole MCUs */
    uint32_t luma_stride, chroma_stride;
    uint32_t luma_bytes, chroma_bytes;  /* the two planes of the output */
    /* where the compressed data begins, as the unit's bit reader takes it */
    uint32_t page;       /* the stream's 256-byte page it lies in */
    uint32_t word;       /* the 32-bit word of the unit's own 512-byte buffer */
    uint32_t bit;        /* the bit inside the 16 bytes that begin there */
    uint32_t half_mark;  /* 0 or 64: which half of that buffer is refilled first */
    uint32_t stream_end; /* the stream's length rounded up to a page */
    uint32_t stream_ctrl; /* "this is all of it", and its length in pages */
};

/* The plan for the picture `h` describes, whose file is `bytes` long and
 * lies at the start of the stream buffer. KERR_OK; KERR_NOSYS for a sampling
 * the driver does not take (grey, or colour sampled another way than 4:2:0,
 * 4:2:2 or 4:4:4) or table selectors past the first two; KERR_INVAL when the
 * data begins past the file's end. */
int jpu_plan_make(const struct jpeg_header *h, uint32_t bytes, struct jpu_plan *out);

/* **The unit scales a picture down by itself**, by 2, 4 or 8 each way
 * (`halvings` 1 to 3): what it writes is that much smaller, and so is
 * everything done with it after. It does so only for pictures of at least
 * JPU_SCALED_SIDE_MIN each way in whole MCUs; for a smaller one, or for
 * `halvings` 0, the plan is left as it is and false is the answer. */
#define JPU_SCALED_SIDE_MIN 128u
bool jpu_plan_scale(struct jpu_plan *p, uint32_t halvings);

/* One Huffman table as the unit's three small tables: for each code length
 * the smallest code, the largest, and the place of its first symbol. A
 * length with no code has all bits set. Each word is its value with the top
 * bit carried up (16 bits for a code, 8 for a place), as the unit reads them. */
void jpu_plan_huffman(const struct jpeg_huffman *t, uint32_t min[JPU_HUFF_LENGTHS], uint32_t max[JPU_HUFF_LENGTHS],
                      uint32_t ptr[JPU_HUFF_LENGTHS]);

/* A symbol as the unit's symbol table takes it: its 8 bits with the top one carried up. */
uint32_t jpu_plan_symbol_word(uint8_t symbol);

#endif
