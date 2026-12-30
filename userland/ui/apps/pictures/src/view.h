/* view — what the picture viewer works out with no window and no file
 * (plan E5.6): how large a picture is drawn at a zoom and where, how far it
 * may be moved, the zoom's steps, which of a folder's names are pictures and
 * in what order, and the steps through them. Pure.
 *
 * **The limit.** A picture's side is at most VIEW_SIDE_MAX (2^20) pixels
 * here: at the largest zoom (800%) it is then 2^23 pixels drawn, which an
 * int32_t holds, and every product on the way is made in 64 bits. A size
 * outside 1..VIEW_SIDE_MAX is no picture: nothing is drawn for it. (What
 * can be decoded is less, and the decoder's own: picture.h, 8192 a side.) */
#ifndef RIO_PICTURES_VIEW_H
#define RIO_PICTURES_VIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define VIEW_SIDE_MAX (1 << 20)
#define VIEW_ZOOM_FIT 0u    /* as large as the space lets it be, and no larger than it is */
#define VIEW_ZOOM_MIN 250u  /* zooms are in thousandths: 25% */
#define VIEW_ZOOM_ACTUAL 1000u
#define VIEW_ZOOM_MAX 8000u /* 800% */
#define VIEW_NAME 256u      /* a file's name with its end: a directory entry's longest */
#define VIEW_STATUS 64u

/* A picture as it is looked at. `pan_x` and `pan_y` are the drawn picture's
 * pixels hidden left of and above the space: 0 while it fits there. */
struct view {
    int32_t picture_w, picture_h;
    uint32_t zoom; /* thousandths, or VIEW_ZOOM_FIT */
    int32_t pan_x, pan_y;
};

/* A picture of that size, fitted, not moved. */
struct view view_of(int32_t picture_w, int32_t picture_h);

/* The zoom the picture is really drawn at in `space`, in thousandths: the
 * view's own, or what fitting comes to (1 at the least; 1000 for a picture
 * smaller than the space, which is not enlarged). 0 for no picture or no space. */
uint32_t view_scale(const struct view *v, struct canvas_rect space);

/* Thousandths as a percentage, rounded, 1 at the least. */
uint32_t view_percent(uint32_t scale);

/* Where the whole picture is drawn, in the window: in the middle of `space`
 * each way it fits, and moved by the pan each way it does not, so it may
 * begin before the space and end after it (the drawing clips). No size for
 * no picture or no space. */
struct canvas_rect view_drawn(const struct view *v, struct canvas_rect space);

/* The pan brought back between the picture's edges: the space never shows
 * what is past them. After the space changed size. */
void view_clamp(struct view *v, struct canvas_rect space);

/* The picture moved by (dx, dy) on the screen, as a drag does, and no
 * further than its edges. True when it moved. */
bool view_pan_by(struct view *v, struct canvas_rect space, int32_t dx, int32_t dy);

/* The step after `scale` going in (direction above 0) or out: 25, 33, 50,
 * 67, 75, 100, 125, 150, 200, 300, 400, 600, 800 percent. Past the ends it
 * is the end. */
uint32_t view_zoom_step(uint32_t scale, int direction);

/* The zoom set to `zoom` (VIEW_ZOOM_FIT, or thousandths brought into
 * VIEW_ZOOM_MIN..VIEW_ZOOM_MAX); what was in the middle of the space stays there. */
void view_zoom_to(struct view *v, struct canvas_rect space, uint32_t zoom);

/* One step in or out from the zoom it is drawn at. A fitted picture already
 * smaller than 25% is not made larger by zooming out. True when it changed. */
bool view_zoom_by(struct view *v, struct canvas_rect space, int direction);

/* "1920 × 1080   50%   3 of 12": the picture's size, its zoom, and its
 * place (`at` from 0) among `count`. Only "3 of 12" for a file that is no
 * picture (it did not decode), and nothing at all with nothing in the list. */
void view_status(const struct view *v, struct canvas_rect space, uint32_t at, uint32_t count, char out[VIEW_STATUS]);

/* ── the folder's pictures ─────────────────────────────────────────────── */

/* Whether a file's name ends as a picture the decoder takes: .png, .jpg,
 * .jpeg, in any case. A name that is only the ending is not one. */
bool view_is_picture(const char *name);

/* The names stepped through: `room` of them at `name` (the caller's memory),
 * `count` in use, `at` the one shown. */
struct view_list {
    char (*name)[VIEW_NAME];
    uint32_t room, count, at;
};

/* A file's name added when it is a picture's. False for any other, one too
 * long, or a full list. */
bool view_list_add(struct view_list *l, const char *name);

/* The list put in order (by name, capitals and small letters together) and
 * `at` set to `given`. **A file that is not in its own folder's list** (no
 * ending, another ending, a folder that could not be read) is the whole
 * list by itself: it was asked for, so it is shown, and there is nothing to
 * step to. */
void view_list_settle(struct view_list *l, const char *given);

enum view_move { VIEW_PREVIOUS, VIEW_NEXT, VIEW_FIRST, VIEW_LAST };

/* The place a move from `at` leads to among `count`: the ends stay the ends
 * (no going round), and with nothing in the list it is 0. */
uint32_t view_step(uint32_t at, uint32_t count, enum view_move move);

/* A path's folder into `dir` ("." for a bare name, "/" for a file of the
 * root's) and its name returned (inside `path`). False when the folder does
 * not fit `room` or there is no name. */
bool view_split_path(const char *path, char *dir, size_t room, const char **name);

#endif
