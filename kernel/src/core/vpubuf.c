#include "core/vpubuf.h"

static uint32_t up(uint32_t v, uint32_t to) {
    return (v + to - 1u) / to * to;
}

/* A side buffer: whole 16s, then whole pages, and a page to spare. */
static uint32_t with_margin(uint32_t bytes) {
    return up(up(bytes, 16u), VPUBUF_MARGIN) + VPUBUF_MARGIN;
}

void vpubuf_sizes_h264(uint32_t width, uint32_t height, struct vpubuf_sizes *out) {
    out->stride = width;
    out->rows = up(height, 32u);
    out->packed_luma = out->stride * out->rows;
    out->packed_chroma = up(out->stride / 2u, 16u) * out->rows;
    out->shown_luma = out->stride * height;
    out->shown = out->shown_luma + out->shown_luma / 2u;
    out->motion = with_margin(((up(width, 256u) / 16u) * (up(height, 16u) / 16u) + 16u) * 80u);
    out->luma_table = with_margin(up(height, 64u) * up(width, 256u) / 32u);
    out->chroma_table = with_margin(up(height, 64u) * up(width / 2u, 256u) / 32u);
}

uint32_t vpubuf_task_bytes(uint32_t vlc, uint32_t param) {
    return vlc * 2u + param * 2u; /* two entropy buffers, two queued commands */
}

uint32_t vpubuf_ring_room(uint32_t size, uint32_t read, uint32_t write) {
    uint32_t used = write >= read ? write - read : size - read + write;
    return size - used > VPUBUF_MARGIN ? size - used - VPUBUF_MARGIN : 0u;
}

uint32_t vpubuf_ring_advance(uint32_t size, uint32_t write, uint32_t n) {
    return (write + n) % size;
}
