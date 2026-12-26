/* vpu_session — one decoding session on the video unit: an instance of the
 * firmware with its working memory and a buffer for the stream. For now it
 * reads the header of a raw H.264 stream and says what the unit found
 * (`echo "probe <file>" > /proc/vpu`); pictures come next. */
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

/* The firmware must be running (vpudev_boot). Creates the session, reads
 * `path` (a raw H.264 stream, Annex B: start codes), gives its start to the
 * unit and has it parse the header. One session at a time. */
int vpu_session_open(const char *path);

/* More of the file into the stream's buffer, as much as there is room for,
 * and the unit told; at the file's end the unit is told that too. */
int vpu_session_feed(void);

/* The unit's read pointer (an address it reported), kept for the room. */
void vpu_session_read_at(uint32_t address);

/* What a picture command is given of the stream: both pointers and the option. */
void vpu_session_stream_args(uint32_t *read, uint32_t *write, uint32_t *option);

/* The session's instance word for commands (vpu_cmd.h). */
uint32_t vpu_session_instance(void);

/* Ends the session: the instance destroyed, the file let go. */
void vpu_session_close(void);

/* Open, then close: what the header says. */
int vpu_session_probe(const char *path);

void vpu_session_stream(struct vpu_stream *out);

/* The probe's result as text, for `/proc/vpu`. */
uint32_t vpu_session_status(char *out, uint32_t room);

#endif
