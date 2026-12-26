/* vpubuf — how much memory the video unit's firmware wants for a stream of a
 * given size, and where the stream's ring buffer stands. The figures are the
 * firmware's own requirements (as Linux's `wave5` states them); a buffer a
 * byte short is a picture that decodes wrongly with no error, so they are
 * pinned by a host test. Pure. */
#ifndef MINIKERN_CORE_VPUBUF_H
#define MINIKERN_CORE_VPUBUF_H

#include <stdint.h>

#define VPUBUF_MARGIN 4096u

/* Every size for one picture size, in bytes. */
struct vpubuf_sizes {
    uint32_t stride;       /* of a frame's luma rows: the width */
    uint32_t rows;         /* a frame's height in memory: whole 32s */
    uint32_t packed_luma;  /* a frame the decoder keeps for itself (packed by the unit) */
    uint32_t packed_chroma;
    uint32_t shown;        /* a frame as it is shown: NV12, luma then chroma */
    uint32_t shown_luma;
    uint32_t motion;       /* per kept frame: motion vectors */
    uint32_t luma_table, chroma_table; /* per kept frame: the packing's offset tables */
};

/* For H.264 pictures `width` x `height` as the stream's header gives them. */
void vpubuf_sizes_h264(uint32_t width, uint32_t height, struct vpubuf_sizes *out);

/* The task memory: `vlc` and `param` are what the header said, per buffer. */
uint32_t vpubuf_task_bytes(uint32_t vlc, uint32_t param);

/* A ring of `size` bytes with a reader at `read` and a writer at `write`
 * (offsets): how many bytes may be written, always leaving `VPUBUF_MARGIN`
 * so that full never looks like empty. */
uint32_t vpubuf_ring_room(uint32_t size, uint32_t read, uint32_t write);

/* The writer's offset after `n` more bytes. */
uint32_t vpubuf_ring_advance(uint32_t size, uint32_t write, uint32_t n);

#endif
