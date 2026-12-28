/* gpu — displayd's desktop composed by the accelerant (plan E2.16).
 *
 * The scene's layers become pictures of the renderer's, kept in step with
 * the scene by what it says changed: a new or resized layer is uploaded
 * whole, a shadow or a glass when its stamp moved, a window's surface and
 * frame where its program or the server drew, the wallpaper and the panel
 * where damage that no window made lies over them. A frame is then the
 * scene as a draw list (scene_list.h), drawn by the GPU inside the damaged
 * part: **straight into the scene's back buffer** when that lies in a named
 * area (back_area.h: nothing is copied), or into a picture of the
 * renderer's that is read back there when it does not. The back buffer is
 * shown as scene_compose's is: the framebuffer, whoever watches it and the
 * display's planes notice nothing.
 *
 * What a processor still does here: it makes each layer's pixels when they
 * change (the scene's shadows, glass and frames; programs draw their own
 * surfaces) and copies changed parts to the GPU. What it no longer does is
 * blend them, which was most of a frame.
 */
#ifndef DISPLAYD_GPU_H
#define DISPLAYD_GPU_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "flip.h"
#include "fromlist.h"
#include "glyphs.h"
#include "text.h"
#include "scene.h"
#include "scene_list.h"

struct accel;
struct back_area;

/* A picture of the renderer's and the size it was made at. */
struct gpu_picture {
    uint32_t number; /* 0: none */
    int32_t width, height;
    uint32_t stamp;  /* the scene's stamp of the layer when it was last uploaded whole */
    /* A program's surface that lies in a named area is not uploaded: the
     * picture is the area's memory (accel_texture_onto), and what the program
     * drew is written out of the caches where it changed. These say which
     * memory: the pixels' address, the area's descriptor and the offset in it. */
    const uint32_t *shared;
    int shared_fd;
    uint64_t shared_offset;
};

/* Answers the named area a program's pixels lie in: its descriptor and the
 * offset of `px` in it, or -1 when they are ordinary memory. */
typedef int (*gpu_area_of)(void *ctx, const uint32_t *px, uint64_t *offset);

struct gpu {
    struct accel *renderer; /* NULL: not open */
    const struct back_area *back; /* where the scene's back buffer lies when it is a named area; NULL: read back */
    gpu_area_of area_of;    /* where programs' surfaces lie; NULL: all are uploaded */
    void *area_ctx;
    uint64_t small_frames;  /* frames a processor composed, being small and plain (scene_small_and_plain) */
    uint64_t shared, freshened; /* surfaces taken as they lie, and parts of them written out of the caches */
    uint32_t not_shared_said;   /* times a surface that could not be shared was reported */
    bool tried;             /* the renderer was opened, or could not be */
    /* **Frames shown by flips** (plan E2.15; DISPLAYD_NO_FLIP is the control): the renderer draws into the display
     * card's two buffers in turn and each finished frame is flipped to at the vsync; the back
     * buffer and its copy to the screen are not used. A buffer is two frames old when its turn
     * comes, so a frame redraws this frame's damage and the one before's (`drawn_before`). */
    struct flip flip;
    bool flipping;
    bool flipped_once;
    struct canvas_rect drawn_before;
    _Atomic uint32_t flip_showing; /* which buffer is on the screen, for the mirror's thread */
    struct gpu_picture wallpaper, panel;
    struct gpu_picture panel_glass; /* the said panel's glass */
    bool panel_listed;              /* the last frame drew the panel from its list: its pixels' picture is behind */
    struct {
        struct gpu_picture shadow, glass, surface, frame;
        struct gpu_picture surface_before; /* the shared picture shown before this one: a program that draws on the GPU shows two in turn */
        struct gpu_picture patch, shape; /* what the renderer makes the glass from (scene_patches_only) */
        struct canvas_tab shaped_for;    /* the tab the shape was drawn for */
        int32_t shaped_radius;
    } window[SCENE_WINDOWS_MAX];
    /* For windows that say what they draw (REQ_SAY): the system's fonts by
     * their numbers, the glyph atlas, its picture, and how a list becomes
     * quads with them. `said_ready`: the fonts were looked for. */
    struct canvas_font fonts[CANVAS_FONTS];
    const struct canvas_font *font_of[CANVAS_FONTS]; /* NULL: not installed */
    struct canvas_atlas *atlas;
    uint8_t *atlas_bgra; /* the atlas's coverage as the picture the glyph shader samples */
    uint32_t atlas_picture;
    struct accel_from said;
    bool said_ready;
    bool fonts_looked_for;
    bool said_off; /* said windows are drawn from their pixels all the same (gpu_said_lists): the control, while it runs */
    uint64_t said_windows; /* windows drawn from their lists, summed over frames */
    uint64_t frames, uploads, made, uploaded_pixels;
    /* Where its frames' time went, in seconds, summed: keeping the pictures
     * in step, drawing (the list, the commands, the GPU), and reading back. */
    double spent_pictures, spent_drawing, spent_reading;
    double spent_listing, spent_recording, spent_handing, spent_waiting; /* parts of drawing, in milliseconds */
};

/* Whether windows that said their content are drawn from the lists (they
 * are, by default) or from their pixels, as if nothing had been said: the
 * same window both ways, for comparing the two pictures. The caller damages
 * the screen. */
void gpu_said_lists(struct gpu *g, bool on);

/* The system's fonts by their numbers (text.h), loaded the first time they
 * are asked for; NULL for one that is not installed. For drawing what
 * programs said, on the GPU or, with scene_paint_said, on a processor. */
const struct canvas_font *const *gpu_fonts(struct gpu *g);

/* While frames are shown by flips: the buffer on the screen as a canvas a processor may read (slowly:
 * the memory is past the caches), for a window lifted onto the drag plane and for the mirror kept in
 * /dev/fb0; false when frames are not flipped (the back buffer is the picture then). */
bool gpu_shown(struct gpu *g, struct canvas *out);

/* The card let go: the console's picture (/dev/fb0) is on the screen again. Before the leaving
 * screen is drawn there. */
void gpu_stop_flipping(struct gpu *g);

/* One line of where the frames' time went, for the server's report. */
void gpu_report(const struct gpu *g);

/* Every window's layers as the GPU has them, a line each: for finding out
 * why a window looks different from scene_compose's. */
void gpu_report_windows(const struct gpu *g, const struct scene *s);

/* Says where the renderer will draw: into `back` when the scene's back
 * buffer lies there (NULL: into a picture of its own, read back). It is
 * opened at the first frame, when a processor has drawn its last. */
void gpu_open(struct gpu *g, const struct back_area *back);

/* Programs' surfaces that `area_of` finds in a named area are drawn from
 * there, with no upload. Only when the GPU draws into the back buffer: the
 * renderer imports memory in that mode alone. */
void gpu_share_surfaces(struct gpu *g, gpu_area_of area_of, void *ctx);
void gpu_close(struct gpu *g);

/* What scene_compose does, on the GPU: the damaged scene drawn into its
 * back buffer, each damaged rectangle shown. Returns how many were, or -1
 * when there is no GPU or the renderer failed (nothing shown, the damage
 * kept: compose it on a processor). */
int32_t gpu_compose(struct gpu *g, struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx);

#endif
