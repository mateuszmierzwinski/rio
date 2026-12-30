/* jpeghdr — a JPEG picture's headers read into what a decoder is set up
 * from (plan K10.12, the JH7110's JPEG unit): the picture's size and
 * sampling, its quantisation and Huffman tables, its restart interval, and
 * where the compressed data begins. Written from the standard (ITU-T T.81).
 * Pure: the bytes are whoever's they are (a camera's), and nothing is read
 * past their end. */
#ifndef MINIKERN_CORE_JPEGHDR_H
#define MINIKERN_CORE_JPEGHDR_H

#include <stdbool.h>
#include <stdint.h>

#define JPEG_COMPONENTS 3u
#define JPEG_TABLES 4u
#define JPEG_SIDE_MAX 8192u

enum jpeg_sampling { JPEG_OTHER, JPEG_400, JPEG_420, JPEG_422, JPEG_444 };

struct jpeg_quant {
    bool present;
    uint16_t value[64]; /* in the order the file gives them: zig-zag */
};

struct jpeg_huffman {
    bool present;
    uint8_t counts[16];   /* how many codes of each length, 1 to 16 bits */
    uint8_t symbols[256]; /* their symbols, shortest codes first */
    uint16_t nsymbols;
};

struct jpeg_component {
    uint8_t id;
    uint8_t h, v;      /* sampling factors */
    uint8_t quant;     /* its quantisation table */
    uint8_t dc, ac;    /* its Huffman tables, from the scan header */
};

struct jpeg_header {
    uint16_t width, height;
    uint8_t components; /* 1 or 3 */
    struct jpeg_component component[JPEG_COMPONENTS];
    struct jpeg_quant quant[JPEG_TABLES];
    struct jpeg_huffman dc[JPEG_TABLES], ac[JPEG_TABLES];
    uint16_t restart_interval; /* in MCUs; 0: none */
    uint32_t data_at;          /* where the compressed data begins, after the scan header */
};

/* The headers of the JPEG in `bytes`. KERR_OK; KERR_INVAL for what is no
 * JPEG or is cut or contradicts itself; KERR_NOSYS for a JPEG this does not
 * decode (progressive, 12-bit, arithmetic coding, more than one scan's worth
 * of components, a side past JPEG_SIDE_MAX). */
int jpeg_header_parse(const uint8_t *bytes, uint32_t n, struct jpeg_header *out);

/* The Huffman tables the standard gives as typical (Annex K.3) put where the
 * picture has none: a camera's pictures commonly leave them out. */
void jpeg_header_standard_tables(struct jpeg_header *h);

/* How its colour is sampled. */
enum jpeg_sampling jpeg_header_sampling(const struct jpeg_header *h);

#endif
