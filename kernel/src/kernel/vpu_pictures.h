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

/* ── a session's pictures, a step at a time (the device, and the runs below) ── */

/* What one picture command gave. */
struct vpu_step {
    bool frame;      /* a frame came out for showing: `index` */
    uint32_t index;
    bool ended;      /* the stream is over: nothing more will come */
};

/* After the session's header: the frame buffers made and registered. */
int vpu_pictures_begin(void);

/* How long one step may wait for the unit before it says KERR_AGAIN with the
 * picture still being decoded (0: three seconds, then it is an error). A
 * device's caller must get back to its writer; a measuring run waits. */
void vpu_pictures_be_patient_for(uint64_t ns);

/* One picture command and its result. KERR_AGAIN when the unit wants more
 * of the stream before it can go on, or needs longer than the patience. */
int vpu_pictures_step(struct vpu_step *out);

/* A shown frame on the screen (KERR_NODEV without one); the frame put up
 * two before it goes back to the decoder. */
int vpu_pictures_put_up(uint32_t index);

/* A shown frame back to the decoder unseen. */
void vpu_pictures_give_back(uint32_t index);

/* Shown frame `index` as memory, for whoever gives it to the GPU: the area
 * all shown frames lie in, where this one begins in it, how long it is, and
 * where in it its chroma begins (NV12: the luma first). KERR_INVAL for a
 * frame there is none of. */
struct area;
int vpu_pictures_frame_memory(uint32_t index, struct area **area, uint64_t *offset, uint32_t *bytes, uint32_t *chroma_at);

/* Before a processor reads shown frame `index`: its range is dropped from
 * the caches, so that what is read is what the unit wrote and not what a
 * processor remembers of the frame that lay there before. */
void vpu_pictures_frame_for_cpu(uint32_t index);

/* Whether a picture command is with the unit, asked and not yet answered
 * (it may be waiting for more of the stream). */
bool vpu_pictures_waiting(void);

/* The frames' geometry, for whoever shows them. */
void vpu_pictures_geometry(uint32_t *width, uint32_t *height, uint32_t *stride, uint32_t *count);

/* The screen let go, nothing held any more. */
void vpu_pictures_end(void);

/* ── the measuring runs of `/proc/vpu` ─────────────────────────────────── */

/* Decodes `path` to its end, or `limit` shown frames (0: all). With `play`
 * each shown frame is put on the screen at its time, by the stream's rate;
 * without, they are decoded as fast as the unit goes. */
int vpu_pictures_run(const char *path, uint32_t limit, bool play);

uint32_t vpu_pictures_status(char *out, uint32_t room);

#endif
