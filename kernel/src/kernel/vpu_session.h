/* vpu_session — one decoding session on the video unit: an instance of the
 * firmware with its working memory and a buffer for the stream. For now it
 * stream is pushed into it by whoever has the bytes (a program through
 * `/dev/video-decoder`, the `/proc/vpu` instrument from a file). */
#ifndef MINIKERN_KERNEL_VPU_SESSION_H
#define MINIKERN_KERNEL_VPU_SESSION_H

#include <stdbool.h>
#include <stdint.h>

/* What the unit read from a stream's header. */
struct vpu_stream {
    int rc;               /* KERR_NODEV: nothing probed yet */
    uint32_t fail, error; /* the unit's reasons: a command refused, a header not decoded */
    uint32_t width, height;
    uint32_t crop_left, crop_right, crop_top, crop_bottom;
    uint32_t frames_needed, reorder_delay;
    uint32_t rate_num, rate_den;
    uint32_t luma_bits, chroma_bits, profile;
    uint32_t vlc_bytes, param_bytes; /* the task memory the pictures will want */
    uint32_t took_ms;                /* the header command, issued to answered */
};

/* The firmware must be running (vpudev_boot). Creates the session: an
 * instance with its working memory and an empty stream buffer. One at a
 * time: KERR_BUSY while another is open. */
int vpu_session_start(void);

/* More of a raw H.264 stream (Annex B: start codes) into the buffer: how
 * many of the bytes there was room for. */
uint32_t vpu_session_push(const uint8_t *bytes, uint32_t n);

/* How many more bytes the stream's buffer takes now, and how many it holds
 * at most (a write larger than that can never be taken whole). */
uint32_t vpu_session_room(void);
uint32_t vpu_session_most(void);

/* How many bytes have been pushed in all, and whether the stream was ended. */
uint64_t vpu_session_pushed(void);
void vpu_session_end_of_stream(void);
bool vpu_session_ended(void);

/* Tells the unit how far the stream now goes (after a push, once the header
 * is read; before that the header command says it). */
int vpu_session_tell(void);

/* Has the unit parse the header from what was pushed so far. */
int vpu_session_header(void);

/* The unit's read pointer (an address it reported), kept for the room. */
void vpu_session_read_at(uint32_t address);

/* What a picture command is given of the stream: both pointers and the option. */
void vpu_session_stream_args(uint32_t *read, uint32_t *write, uint32_t *option);

/* The session's instance word for commands (vpu_cmd.h). */
uint32_t vpu_session_instance(void);

/* Ends the session: the instance destroyed. */
void vpu_session_close(void);

void vpu_session_stream(struct vpu_stream *out);

/* The last header's answers as text, for `/proc/vpu`. */
uint32_t vpu_session_status(char *out, uint32_t room);

#endif
