/* uvc — the USB Video Class's bytes (plan K10.3): what a camera says it can
 * send, the block that settles a format with it, and its pictures put
 * together from the packets they come in. Pure: no controller, no memory.
 *
 * From the class specification (UVC 1.1) and a Logitech C922's descriptors
 * read on the board; no line of another driver. Only what a webcam needs:
 * one VideoStreaming interface, MJPEG and YUY2 frames, an isochronous
 * endpoint with a setting for each packet size. */
#ifndef MINIKERN_CORE_UVC_H
#define MINIKERN_CORE_UVC_H

#include <stdbool.h>
#include <stdint.h>

#define UVC_MJPEG 1u
#define UVC_YUY2 2u
#define UVC_FRAMES 40u
#define UVC_ALTS 12u
#define UVC_INTERVALS 8u
#define UVC_PROBE_BYTES 26u
#define UVC_CT_AE_PRIORITY 0x03u /* the camera terminal's control selector for it (UVC 1.1, A.9.4) */ /* the probe and commit block of UVC 1.0, which every camera takes */

struct uvc_frame {
    uint8_t format;       /* UVC_MJPEG or UVC_YUY2 */
    uint8_t format_index; /* the camera's numbers for the two, as the probe names them */
    uint8_t frame_index;
    uint16_t width, height;
    uint32_t max_bytes;                /* the most a picture takes, as the camera says */
    uint32_t interval[UVC_INTERVALS];  /* the times between pictures it offers, in 100 ns, shortest first */
    uint8_t intervals;
};

/* One setting of the streaming interface: the endpoint at one packet size. */
struct uvc_alt {
    uint8_t setting;
    uint8_t endpoint;
    uint16_t max_packet;  /* bytes a transaction */
    uint8_t transactions; /* 1 to 3 a microframe */
    uint8_t b_interval;
};

struct uvc_camera {
    uint8_t configuration; /* bConfigurationValue */
    uint8_t interface;     /* the VideoStreaming interface */
    uint8_t control_interface; /* the VideoControl interface */
    uint8_t camera_terminal;   /* its camera terminal; 0: none found */
    bool exposure_priority;    /* the camera has the "auto-exposure priority" control: it may slow its
                                * pictures in dim light unless told not to */
    struct uvc_frame frame[UVC_FRAMES];
    uint32_t frames;
    struct uvc_alt alt[UVC_ALTS];
    uint32_t alts;
};

/* What a configuration descriptor says of its camera. KERR_NOENT when it
 * has no VideoStreaming interface with a frame and an isochronous endpoint,
 * KERR_INVAL for bytes that are not a configuration. Lengths are checked:
 * the bytes are a device's. */
int uvc_parse(const uint8_t *bytes, uint32_t len, struct uvc_camera *out);

/* The frame of that format and size, or NULL. */
const struct uvc_frame *uvc_frame_of(const struct uvc_camera *c, uint8_t format, uint16_t width, uint16_t height);

/* The interval the frame offers for `fps` pictures a second: the shortest
 * that is not faster than asked, or its slowest when every one is faster.
 * 0 when it lists none. */
uint32_t uvc_interval_for(const struct uvc_frame *f, uint32_t fps);

/* The probe (and commit) block asking for that frame at that interval. */
void uvc_probe(const struct uvc_frame *f, uint32_t interval, uint8_t out[UVC_PROBE_BYTES]);

/* What the camera answered: the most bytes a picture and a payload take.
 * False when the answer is too short or says nothing usable. */
bool uvc_probe_answer(const uint8_t *in, uint32_t len, uint32_t *max_frame, uint32_t *max_payload);

/* The setting with the smallest packets that still carry `payload` bytes a
 * microframe in at most `transactions` transactions; NULL when none does. */
const struct uvc_alt *uvc_alt_for(const struct uvc_camera *c, uint32_t payload, uint32_t transactions);

/* A picture being put together from payloads. `frame` is the caller's
 * memory of `room` bytes. */
struct uvc_assembler {
    uint8_t *frame;
    uint32_t room, bytes;
    uint8_t fid;
    bool started; /* a payload of this picture was taken */
    bool broken;  /* it lost a piece or the camera said so: dropped at its end */
    uint64_t pictures, dropped;
};

/* One payload (a packet as it came, header first). True when it ended a
 * whole picture: its `bytes` are in `frame`, and the next payload starts
 * the next one. A payload with a header that lies about its length, or of
 * a picture too big for `room`, breaks the picture and no more. */
bool uvc_take_payload(struct uvc_assembler *a, const uint8_t *payload, uint32_t n);

#endif
