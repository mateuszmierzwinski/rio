/* scene_list — the desktop's picture as a draw list for the accelerant (plan
 * E2.16): the same layers scene_compose blends on a processor, bottom up,
 * as quads the GPU blends.
 *
 * Every layer the scene keeps (the wallpaper, a window's shadow, its glass,
 * what its program drew, its frame, the panel) is a picture of the
 * renderer's, premultiplied as the scene keeps it; this says where each
 * goes. Opaque ones (the wallpaper, a GPU-drawn or XRGB window's body, the
 * middle of a glass cut wholly from the screen) are solid quads, which the
 * renderer draws first and which hide what is under them for nothing. Pure: no GPU here, tested on the host.
 *
 * Not yet as scene_compose has it: the three round corners of a program's
 * body under a tab show its glass and not its own pixels (scene_compose
 * cuts those pixels to the glass's shape on a processor). */
#ifndef DISPLAYD_SCENE_LIST_H
#define DISPLAYD_SCENE_LIST_H

#include <stdint.h>

#include "drawlist.h"
#include "fromlist.h"
#include "scene.h"

/* The renderer's picture for each of the scene's canvases; 0: none. */
struct scene_pictures {
    uint32_t wallpaper, panel;
    uint32_t panel_glass; /* the said panel's glass; 0: the panel is drawn from `panel`, its pixels */
    struct {
        uint32_t shadow, surface, frame;
        /* The window's glass: whole, as scene_compose keeps it; or, with
         * scene_patches_only, its patch (sampled smoothly) and its shape (the
         * window's size, its alpha the window's outline), from which the
         * renderer makes the glass itself. */
        uint32_t glass, patch, shape;
    } window[SCENE_WINDOWS_MAX]; /* by window slot */
    /* How a window's said list becomes quads (its fonts, the glyph atlas and
     * the atlas's picture); NULL: said windows are drawn from their pixels. */
    struct accel_from *said;
};

/* The scene added to `l`, clipped to `inside`: a part of the screen that
 * will be looked at (a damaged rectangle). Called once for each such part,
 * on a list the caller emptied: the parts are apart, so what is drawn for
 * one hides nothing of another. */
void scene_list(const struct scene *s, const struct scene_pictures *p, struct canvas_rect inside,
                struct accel_list *l);

#endif
