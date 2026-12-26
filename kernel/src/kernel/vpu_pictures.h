/* vpu_pictures — a stream's pictures out of the video unit: its frame
 * buffers made and registered, a decode command a picture, each result
 * read. For now a measuring run from `/proc/vpu`
 * (`echo "decode <file>" > /proc/vpu`): how many pictures a second the unit
 * decodes, and checksums of a few shown frames to compare with a software
 * decoder's (H.264 decodes to the same bits everywhere). */
#ifndef MINIKERN_KERNEL_VPU_PICTURES_H
#define MINIKERN_KERNEL_VPU_PICTURES_H

#include <stdbool.h>
#include <stdint.h>

#define VPU_SUMS 4u

struct vpu_run {
    int rc;                     /* KERR_NODEV: no run yet */
    uint32_t fail;              /* the unit's reason for a refused command */
    uint32_t decoded, shown;    /* pictures decoded; frames that came out for showing */
    uint32_t errors;            /* pictures the unit said it could not decode */
    uint32_t no_frame;          /* commands that found no free frame */
    uint32_t late;              /* played: frames put up more than a frame after their time */
    uint32_t late_worst_ms;
    uint32_t wall_ms;           /* the whole run */
    uint32_t unit_ms;           /* summed: a command issued until the unit said done */
    uint32_t worst_us;          /* the longest of those */
    uint32_t sum_at[VPU_SUMS];  /* which shown frames were summed */
    uint32_t sum[VPU_SUMS];
};

/* Where shown frames go when a run plays them: a plane of the display
 * controller that scans NV12 itself. Given by the composition root. */
struct vpu_screen {
    /* The first frame: its two planes, bytes a line, and its size. */
    int (*show)(uint64_t luma, uint64_t chroma, uint32_t stride, uint32_t width, uint32_t height);
    /* Each later one: only the addresses change. */
    void (*next)(uint64_t luma, uint64_t chroma);
    void (*hide)(void);
};
void vpu_pictures_set_screen(const struct vpu_screen *screen);

/* Decodes `path` to its end, or `limit` shown frames (0: all). With `play`
 * each shown frame is put on the screen at its time, by the stream's rate;
 * without, they are decoded as fast as the unit goes. */
int vpu_pictures_run(const char *path, uint32_t limit, bool play);

uint32_t vpu_pictures_status(char *out, uint32_t room);

#endif
