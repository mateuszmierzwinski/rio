/* vpu_token — what the video unit's decoder module (plugin/rio_vpu.c) hands
 * VLC in place of a picture, and rio-vlc reads back when VLC says the
 * picture is due. VLC's pipeline carries pictures as pixels in memory; the
 * unit's frames never are (the GPU samples them where they lie), so the
 * module sends a 16x16 "picture" whose first bytes are this: which frame of
 * the unit it stands for and how to give it back. VLC keeps time, order
 * and sound around it as around any picture. Both ends are in one process. */
#ifndef RIO_VLC_VPU_TOKEN_H
#define RIO_VLC_VPU_TOKEN_H

#include <stdint.h>

#define VPU_TOKEN_MAGIC 0x564f4952u /* "RIOV" */
#define VPU_TOKEN_SIDE 16u          /* the stand-in picture's width and height */

struct vpu_token {
    uint32_t magic;
    uint32_t serial;   /* the decoder's session: another one has other frames behind the same numbers */
    uint32_t sequence; /* frames in the order they are shown, from 1 */
    uint32_t index;    /* the unit's frame */
    uint32_t width, height, stride; /* the frame: NV12, `stride` bytes a row */
    int32_t device;    /* /dev/video-decoder, open in this process */
    /* Called when VLC says the stand-in is due, before that call returns:
     * the frame is the player's from here, and does not go back to the
     * decoder when VLC lets the stand-in go. */
    void (*claim)(uint32_t serial, uint32_t sequence);
    /* Called once the player is done with frames: every claimed frame up
     * to `sequence` goes back to the decoder. */
    void (*displayed)(uint32_t serial, uint32_t sequence);
};

#endif
