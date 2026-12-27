/* gpu — displayd's desktop composed by the accelerant (plan E2.16).
 *
 * The scene's layers become pictures of the renderer's, kept in step with
 * the scene by what it says changed: a new or resized layer is uploaded
 * whole, a shadow or a glass when its stamp moved, a window's surface and
 * frame where its program or the server drew, the wallpaper and the panel
 * where damage that no window made lies over them. A frame is then the
 * scene as a draw list (scene_list.h), drawn by the GPU and read back into
 * the scene's back buffer, which is shown as scene_compose's is: the
 * framebuffer, whoever watches it and the display's planes notice nothing.
 *
 * What a processor still does here: it makes each layer's pixels when they
 * change (the scene's shadows, glass and frames; programs draw their own
 * surfaces), copies changed parts to the GPU and the frame back. What it no
 * longer does is blend them, which was most of a frame.
 */
#ifndef DISPLAYD_GPU_H
#define DISPLAYD_GPU_H

#include <stdbool.h>
#include <stdint.h>

#include "scene.h"
#include "scene_list.h"

struct accel;

/* A picture of the renderer's and the size it was made at. */
struct gpu_picture {
    uint32_t number; /* 0: none */
    int32_t width, height;
    uint32_t stamp;  /* the scene's stamp of the layer when it was last uploaded whole */
};

struct gpu {
    struct accel *renderer; /* NULL: not open */
    struct gpu_picture wallpaper, panel;
    struct {
        struct gpu_picture shadow, glass, surface, frame;
    } window[SCENE_WINDOWS_MAX];
    uint64_t frames, uploads, made, uploaded_pixels;
    /* Where its frames' time went, in seconds, summed: keeping the pictures
     * in step, drawing (the list, the commands, the GPU), and reading back. */
    double spent_pictures, spent_drawing, spent_reading;
};

/* One line of where the frames' time went, for the server's report. */
void gpu_report(const struct gpu *g);

/* Opens the renderer for a picture of the scene's size. False when there is
 * no GPU to open (said on stderr): the caller composes on a processor. */
bool gpu_open(struct gpu *g, const struct scene *s);
void gpu_close(struct gpu *g);

/* What scene_compose does, on the GPU: the damaged scene drawn, read into
 * its back buffer, each damaged rectangle shown. Returns how many were, or
 * -1 when the renderer failed (nothing shown, the damage kept: compose it
 * on a processor). */
int32_t gpu_compose(struct gpu *g, struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx);

#endif
