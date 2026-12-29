/* usbvideo — a USB camera as `/dev/video0` (plan K10.3; Matt, 2026-12-29:
 * "just do UVC video driver there built in").
 *
 * The class's bytes are core/uvc.h's; the isochronous endpoint is the xHCI
 * driver's. A holder (one at a time, root's) asks what the camera offers,
 * settles a format, starts it, and reads whole pictures:
 *
 *   ioctl VIDEO_LIST   (struct video_list)   every format and size offered
 *   ioctl VIDEO_SETUP  (struct video_setup)  one of them, at so many a second;
 *                                             the most bytes a picture takes comes back
 *   ioctl VIDEO_START / VIDEO_STOP
 *   ioctl VIDEO_STATUS (struct video_status)
 *   read                                      blocks until a picture newer than the
 *                                             last one read is whole: its bytes (a JPEG
 *                                             file for VIDEO_MJPEG, YUYV rows for
 *                                             VIDEO_YUY2); poll says EPOLLIN
 *
 * Our own interface, not V4L2: a picture is read whole, the newest wins,
 * and one that lost a packet is never handed out. The first camera found;
 * the node stays once made and answers ENODEV while none is plugged in. */
#ifndef MINIKERN_KERNEL_USBVIDEO_H
#define MINIKERN_KERNEL_USBVIDEO_H

#include <stdbool.h>
#include <stdint.h>

#define VIDEO_LIST 0xc2847601u   /* our own numbers */
#define VIDEO_SETUP 0xc0147602u
#define VIDEO_START 0x00007603u
#define VIDEO_STOP 0x00007604u
#define VIDEO_STATUS 0x80207605u

#define VIDEO_MJPEG 1u /* core/uvc.h's UVC_MJPEG and UVC_YUY2 */
#define VIDEO_YUY2 2u
#define VIDEO_MODES 40u
#define VIDEO_PICTURE_MAX (4u << 20) /* the largest picture kept: a 1080p YUY2 frame is 4,147,200 bytes */

struct video_mode {
    uint32_t format, width, height;
    uint32_t fps; /* the fastest it offers at this size */
};

struct video_list {
    uint32_t count;
    struct video_mode mode[VIDEO_MODES];
};

struct video_setup {
    uint32_t format, width, height, fps;
    uint32_t max_bytes; /* out: the room a read needs */
};

struct video_status {
    uint64_t pictures, dropped; /* whole pictures put together; ones that lost a piece */
    uint64_t packets;
    uint32_t running;
    uint32_t packet_bytes;      /* the endpoint's packet size settled on */
};

/* Looks at enumerated device `device`: when it is a camera and none is in
 * use, it is taken. KERR_OK then, KERR_NOENT for any other device,
 * KERR_BUSY when one is in use already. */
int usbvideo_attach(uint32_t device);

/* The device was pulled out: true when it was the camera. */
bool usbvideo_gone(uint32_t device);

/* `/proc/usbvideo`. */
uint32_t usbvideo_text(char *out, uint32_t room);

#endif
