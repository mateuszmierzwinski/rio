/* jpuplan — see jpuplan.h. */
#include "core/jpuplan.h"

#include "core/bytes.h"

#include "core/errno.h"

#define CTRL_TABLES_LOADED (1u << 6)
#define DPB_CBCR_INTERLEAVED 2u
#define CHROMA_ONCE 5u /* a chroma component sampled once across and once down */
#define STREAM_ALL (1u << 31)

/* What depends on the sampling alone. */
struct shape {
    uint32_t blocks;     /* 8x8 blocks in an MCU */
    uint32_t mcu_w, mcu_h;
    uint32_t requests;
    uint32_t chroma_rows; /* chroma rows for one row of luma, in halves: 1 = half as many */
};

static bool shape_of(enum jpeg_sampling s, struct shape *out) {
    switch (s) {
    case JPEG_420: *out = (struct shape){6, 16, 16, 4, 1}; return true;
    case JPEG_422: *out = (struct shape){4, 16, 8, 4, 2}; return true;
    case JPEG_444: *out = (struct shape){3, 8, 8, 8, 2}; return true;
    default: return false;
    }
}

static uint32_t up_to(uint32_t v, uint32_t unit) {
    return (v + unit - 1u) / unit * unit;
}

/* The three components' table choices as the unit's three-bit word: the first component's in the top bit. */
static bool selectors(const struct jpeg_header *h, uint32_t *dc, uint32_t *ac) {
    *dc = *ac = 0;
    for (uint32_t i = 0; i < JPEG_COMPONENTS; i++) {
        if (h->component[i].dc > 1u || h->component[i].ac > 1u) {
            return false;
        }
        *dc = *dc << 1 | h->component[i].dc;
        *ac = *ac << 1 | h->component[i].ac;
    }
    return true;
}

/* Where the compressed data begins, for the unit's bit reader. */
static void place_the_data(uint32_t at, struct jpu_plan *p) {
    p->page = at / JPU_PAGE;
    p->word = ((at & 0xf0u) >> 2) + ((p->page & 1u) != 0 ? 64u : 0u);
    p->bit = (at & 0x0fu) * 8u;
    p->half_mark = (p->page & 1u) != 0 ? 0u : 64u;
}

/* The output: a plane of luma, and one of Cb and Cr side by side. */
static void size_the_output(const struct shape *s, bool chroma_full_width, struct jpu_plan *p) {
    p->luma_stride = p->width;
    p->chroma_stride = chroma_full_width ? 2u * p->width : p->width;
    p->luma_bytes = p->luma_stride * p->height;
    p->chroma_bytes = p->chroma_stride * (p->height * s->chroma_rows / 2u);
}

int jpu_plan_make(const struct jpeg_header *h, uint32_t bytes, struct jpu_plan *out) {
    enum jpeg_sampling sampling = jpeg_header_sampling(h);
    struct shape s;
    uint32_t dc, ac;
    memset(out, 0, sizeof *out);
    if (!shape_of(sampling, &s) || !selectors(h, &dc, &ac)) {
        return KERR_NOSYS;
    }
    if (h->data_at == 0 || h->data_at >= bytes) {
        return KERR_INVAL;
    }
    out->width = up_to(h->width, s.mcu_w), out->height = up_to(h->height, s.mcu_h);
    out->pic_ctrl = ac << 13 | dc << 7 | CTRL_TABLES_LOADED;
    out->pic_size = out->width << 16 | out->height;
    out->mcu_info = s.blocks << 17 | 3u << 14 | ((s.mcu_w >> 3) << 3 | (s.mcu_h >> 3)) << 8 | CHROMA_ONCE << 4 | CHROMA_ONCE;
    out->op_info = s.requests;
    out->dpb_config = DPB_CBCR_INTERLEAVED;
    out->restart_interval = h->restart_interval;
    place_the_data(h->data_at, out);
    size_the_output(&s, sampling == JPEG_444, out);
    out->stream_end = up_to(bytes, JPU_PAGE);
    out->stream_ctrl = STREAM_ALL | out->stream_end / JPU_PAGE;
    return KERR_OK;
}

#define SCALE_ON (1u << 4)

bool jpu_plan_scale(struct jpu_plan *p, uint32_t halvings) {
    uint32_t full_w = p->pic_size >> 16, full_h = p->pic_size & 0xffffu;
    bool chroma_full_width = p->chroma_stride == 2u * p->luma_stride;
    uint32_t chroma_rows_twice = p->luma_bytes != 0 ? 2u * p->chroma_bytes / p->chroma_stride * p->luma_stride / p->luma_bytes : 0;
    if (halvings == 0 || halvings > 3u || full_w < JPU_SCALED_SIDE_MIN || full_h < JPU_SCALED_SIDE_MIN) {
        return false;
    }
    p->scl_info = SCALE_ON | halvings << 2 | halvings;
    p->width = full_w >> halvings, p->height = full_h >> halvings;
    p->luma_stride = p->width;
    p->chroma_stride = chroma_full_width ? 2u * p->width : p->width;
    p->luma_bytes = p->luma_stride * p->height;
    p->chroma_bytes = p->chroma_stride * (p->height * chroma_rows_twice / 2u);
    return true;
}

static uint32_t carried_up(uint32_t v, uint32_t bits) {
    return (v >> (bits - 1u) & 1u) != 0 ? v | ~((1u << bits) - 1u) : v;
}

uint32_t jpu_plan_symbol_word(uint8_t symbol) {
    return carried_up(symbol, 8u);
}

void jpu_plan_huffman(const struct jpeg_huffman *t, uint32_t min[JPU_HUFF_LENGTHS], uint32_t max[JPU_HUFF_LENGTHS],
                      uint32_t ptr[JPU_HUFF_LENGTHS]) {
    uint32_t code = 0, place = 0;
    bool begun = false;
    for (uint32_t i = 0; i < JPU_HUFF_LENGTHS; i++) {
        uint32_t n = t->present ? t->counts[i] : 0u;
        if (n == 0) {
            min[i] = max[i] = ptr[i] = 0xffffffffu;
            code = begun ? code << 1 : code;
            continue;
        }
        ptr[i] = carried_up(place & 0xffu, 8u);
        min[i] = carried_up(code & 0xffffu, 16u);
        max[i] = carried_up((code + n - 1u) & 0xffffu, 16u);
        place += n;
        code = (code + n) << 1;
        begun = true;
    }
}
