/* jpeghdr — see jpeghdr.h. */
#include "core/jpeghdr.h"

#include <stddef.h>
#include "core/bytes.h"

#include "core/errno.h"

#define M_SOF0 0xc0u /* baseline */
#define M_SOF1 0xc1u /* extended sequential: taken when it is 8-bit and Huffman */
#define M_DHT 0xc4u
#define M_SOI 0xd8u
#define M_EOI 0xd9u
#define M_SOS 0xdau
#define M_DQT 0xdbu
#define M_DRI 0xddu

static uint32_t be16(const uint8_t *at) {
    return (uint32_t)at[0] << 8 | at[1];
}

/* One quantisation table segment, which may hold several tables. */
static int take_quant(const uint8_t *seg, uint32_t len, struct jpeg_header *h) {
    for (uint32_t at = 0; at < len;) {
        uint32_t precision = seg[at] >> 4, id = seg[at] & 15u, bytes = precision != 0 ? 128u : 64u;
        if (id >= JPEG_TABLES || precision > 1u || at + 1u + bytes > len) {
            return KERR_INVAL;
        }
        for (uint32_t i = 0; i < 64u; i++) {
            h->quant[id].value[i] = (uint16_t)(precision != 0 ? be16(seg + at + 1u + 2u * i) : seg[at + 1u + i]);
        }
        h->quant[id].present = true;
        at += 1u + bytes;
    }
    return KERR_OK;
}

/* One Huffman table segment, which may hold several tables. */
static int take_huffman(const uint8_t *seg, uint32_t len, struct jpeg_header *h) {
    for (uint32_t at = 0; at < len;) {
        uint32_t ac = seg[at] >> 4, id = seg[at] & 15u, total = 0;
        struct jpeg_huffman *t = ac != 0 ? &h->ac[id & 3u] : &h->dc[id & 3u];
        if (id >= JPEG_TABLES || ac > 1u || at + 17u > len) {
            return KERR_INVAL;
        }
        for (uint32_t i = 0; i < 16u; i++) {
            total += seg[at + 1u + i];
        }
        if (total > 256u || at + 17u + total > len) {
            return KERR_INVAL;
        }
        memcpy(t->counts, seg + at + 1u, 16u);
        memcpy(t->symbols, seg + at + 17u, total);
        t->nsymbols = (uint16_t)total, t->present = true;
        at += 17u + total;
    }
    return KERR_OK;
}

/* The frame header: size, and each component's sampling and table. */
static int take_frame(const uint8_t *seg, uint32_t len, struct jpeg_header *h) {
    uint32_t n = len >= 6u ? seg[5] : 0u;
    if (len < 6u || seg[0] != 8u) {
        return len < 6u ? KERR_INVAL : KERR_NOSYS; /* 12-bit samples */
    }
    h->height = (uint16_t)be16(seg + 1), h->width = (uint16_t)be16(seg + 3);
    if ((n != 1u && n != 3u) || len < 6u + 3u * n || h->components != 0) {
        return (n != 1u && n != 3u) && len >= 6u + 3u * n ? KERR_NOSYS : KERR_INVAL;
    }
    if (h->width == 0 || h->height == 0 || h->width > JPEG_SIDE_MAX || h->height > JPEG_SIDE_MAX) {
        return h->width == 0 || h->height == 0 ? KERR_INVAL : KERR_NOSYS;
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *c = seg + 6u + 3u * i;
        h->component[i] = (struct jpeg_component){.id = c[0], .h = (uint8_t)(c[1] >> 4), .v = (uint8_t)(c[1] & 15u), .quant = c[2]};
        if (h->component[i].h == 0 || h->component[i].h > 4u || h->component[i].v == 0 || h->component[i].v > 4u || c[2] >= JPEG_TABLES) {
            return KERR_INVAL;
        }
    }
    h->components = (uint8_t)n;
    return KERR_OK;
}

/* The scan header: which Huffman tables each component uses. One scan of all the components, as baseline pictures have. */
static int take_scan(const uint8_t *seg, uint32_t len, struct jpeg_header *h) {
    uint32_t n = len >= 1u ? seg[0] : 0u;
    if (h->components == 0 || n != h->components || len < 1u + 2u * n + 3u) {
        return h->components != 0 && n != 0 && n < h->components && len >= 1u + 2u * n + 3u ? KERR_NOSYS : KERR_INVAL;
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *c = seg + 1u + 2u * i;
        struct jpeg_component *of = NULL;
        for (uint32_t k = 0; k < n; k++) {
            of = h->component[k].id == c[0] ? &h->component[k] : of;
        }
        if (of == NULL || (c[1] >> 4) >= JPEG_TABLES || (c[1] & 15u) >= JPEG_TABLES) {
            return KERR_INVAL;
        }
        of->dc = (uint8_t)(c[1] >> 4), of->ac = (uint8_t)(c[1] & 15u);
    }
    return KERR_OK;
}

/* One segment by its marker; segments this has no use for are passed over. */
static int take_segment(uint32_t marker, const uint8_t *seg, uint32_t len, struct jpeg_header *h) {
    switch (marker) {
    case M_DQT: return take_quant(seg, len, h);
    case M_DHT: return take_huffman(seg, len, h);
    case M_SOF0:
    case M_SOF1: return take_frame(seg, len, h);
    case M_DRI:
        h->restart_interval = len >= 2u ? (uint16_t)be16(seg) : 0u;
        return len >= 2u ? KERR_OK : KERR_INVAL;
    case M_SOS: return take_scan(seg, len, h);
    default: return (marker >= 0xc2u && marker <= 0xcfu && marker != 0xc8u) ? KERR_NOSYS : KERR_OK; /* the other ways of coding a frame */
    }
}

/* Every table a component points to is there. */
static bool complete(const struct jpeg_header *h) {
    for (uint32_t i = 0; i < h->components; i++) {
        if (!h->quant[h->component[i].quant].present) {
            return false;
        }
    }
    return h->components != 0;
}

int jpeg_header_parse(const uint8_t *bytes, uint32_t n, struct jpeg_header *out) {
    uint32_t at = 2;
    memset(out, 0, sizeof *out);
    if (n < 4u || bytes[0] != 0xffu || bytes[1] != M_SOI) {
        return KERR_INVAL;
    }
    while (at + 4u <= n) {
        uint32_t marker = bytes[at + 1u], len = be16(bytes + at + 2u);
        int rc;
        if (bytes[at] != 0xffu || marker == M_EOI || len < 2u || at + 2u + len > n) {
            return KERR_INVAL;
        }
        rc = take_segment(marker, bytes + at + 4u, len - 2u, out);
        if (rc != KERR_OK) {
            return rc;
        }
        at += 2u + len;
        if (marker == M_SOS) {
            out->data_at = at;
            return complete(out) ? KERR_OK : KERR_INVAL;
        }
    }
    return KERR_INVAL; /* no scan before the end */
}

/* Annex K.3 of the standard: the typical tables, luminance then chrominance. */
static const uint8_t dc_counts[2][16] = {{0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0}, {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}};
static const uint8_t dc_symbols[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t ac_counts[2][16] = {{0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d}, {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}};
static const uint8_t ac_symbols[2][162] = {
    {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1,
     0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26,
     0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56,
     0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85,
     0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa,
     0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6,
     0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9,
     0xfa},
    {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42,
     0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19,
     0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55,
     0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83,
     0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8,
     0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
     0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9,
     0xfa}};

static void standard_table(struct jpeg_huffman *t, const uint8_t counts[16], const uint8_t *symbols, uint16_t n) {
    if (!t->present) {
        memcpy(t->counts, counts, 16u);
        memcpy(t->symbols, symbols, n);
        t->nsymbols = n, t->present = true;
    }
}

void jpeg_header_standard_tables(struct jpeg_header *h) {
    for (uint32_t i = 0; i < 2u; i++) {
        standard_table(&h->dc[i], dc_counts[i], dc_symbols, 12u);
        standard_table(&h->ac[i], ac_counts[i], ac_symbols[i], 162u);
    }
}

enum jpeg_sampling jpeg_header_sampling(const struct jpeg_header *h) {
    const struct jpeg_component *y = &h->component[0];
    bool chroma_once = h->components == 3u && h->component[1].h == 1u && h->component[1].v == 1u && h->component[2].h == 1u &&
                       h->component[2].v == 1u;
    if (h->components == 1u) {
        return JPEG_400;
    }
    if (!chroma_once) {
        return JPEG_OTHER;
    }
    if (y->h == 2u && y->v == 2u) {
        return JPEG_420;
    }
    return y->h == 2u && y->v == 1u ? JPEG_422 : y->h == 1u && y->v == 1u ? JPEG_444 : JPEG_OTHER;
}
