/* frame — a camera's picture made ready for a window (plan K10.3): the
 * uncompressed format turned into pixels, where a picture of one shape goes
 * in a space of another, which of the camera's sizes the program offers,
 * and what a photograph is called. Pure. */
#ifndef RIO_WEBCAM_FRAME_H
#define RIO_WEBCAM_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "canvas.h"

#define FRAME_MJPEG 1u /* the kernel's VIDEO_MJPEG and VIDEO_YUY2 */
#define FRAME_YUY2 2u
#define FRAME_CHOICES 3u
#define FRAME_NAME 64u

struct frame_mode {
    uint32_t format, width, height;
    uint32_t fps; /* the fastest the camera offers it */
};

/* `width` x `height` of YUYV (two pixels in four bytes: Y0 U Y1 V, BT.601
 * limited range, as cameras send it) into opaque pixels. `bytes` shorter
 * than the picture needs: false, and nothing is written. */
bool frame_from_yuy2(const uint8_t *yuy2, size_t bytes, uint32_t width, uint32_t height, uint32_t *px);

/* **A picture as the chip's JPEG unit gives it** (/dev/jpeg-decoder, plan
 * K10.12): a plane of luma and a plane of Cb and Cr side by side, in JPEG's
 * own full range. `chroma_across` and `chroma_down` say how many luma
 * samples one chroma pair serves each way (2 and 1 for a camera's 4:2:2,
 * 2 and 2 for 4:2:0, 1 and 1 for 4:4:4). */
struct frame_planes {
    const uint8_t *luma, *chroma;
    uint32_t width, height;
    uint32_t luma_stride, chroma_stride;
    uint32_t chroma_across, chroma_down;
};

/* The picture made `out_w` x `out_h` opaque pixels, each from the sample
 * nearest its place: a window smaller than the picture is filled from only
 * the samples it shows, with no scaling pass after. False, with nothing
 * written, for an empty size, one larger than the picture, or planes that
 * make no sense. */
bool frame_from_planes(const struct frame_planes *p, uint32_t out_w, uint32_t out_h, uint32_t *px);

/* How many times the JPEG unit may halve a picture each way (0 to 3) and
 * still give one at least as large as the space it is shown in. */
uint32_t frame_halvings_for(uint32_t picture_w, uint32_t picture_h, uint32_t space_w, uint32_t space_h);

/* The largest rectangle of the picture's shape inside `space`, in its middle. */
struct canvas_rect frame_fit(int32_t picture_w, int32_t picture_h, struct canvas_rect space);

/* The sizes offered, smallest first: 640x480, 1280x720 and 1920x1080, each
 * in the uncompressed format when the camera gives it at 25 a second or
 * more (no decoding, so it is the smoothest) and as MJPEG otherwise. How
 * many of the three the camera has. */
uint32_t frame_choices(const struct frame_mode *offered, uint32_t count, struct frame_mode out[FRAME_CHOICES]);

/* The camera's largest MJPEG size: what a photograph is taken at. False when it has none. */
bool frame_largest_jpeg(const struct frame_mode *offered, uint32_t count, struct frame_mode *out);

/* "webcam-20261229-150405.jpg" for a photograph taken at `when` (local time as given). */
void frame_photo_name(const struct tm *when, char out[FRAME_NAME]);

#endif
