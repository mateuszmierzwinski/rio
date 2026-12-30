/* layout — where everything stands in the image editor's window, and what a
 * press there means (plan E5.3). The window, top to bottom: the menu bar; a
 * bar of the tool's options (size, hardness, opacity, tolerance, Filled);
 * then the tools down the left, the picture in the middle and the layers at
 * the right (the list, top layer first, then the active layer's opacity and
 * blend mode and the buttons); a row with the two colours and the palette;
 * the status line. The window can be made any size from LAYOUT_LEAST_W x
 * LAYOUT_LEAST_H up: the picture's space takes what is over.
 *
 * Also the small dialog of sliders that opens over the window, a slider's
 * arithmetic, the palette's colours and the status line's words. Pure:
 * geometry and text only. */
#ifndef RIO_IMAGE_LAYOUT_H
#define RIO_IMAGE_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "draw.h"

#define LAYOUT_START_W 1100 /* fits the board's 1280 x 720 screen */
#define LAYOUT_START_H 620
#define LAYOUT_LEAST_W 880
#define LAYOUT_LEAST_H 560
#define LAYOUT_TOP 48        /* under the window's tab (24) and the menu bar (24) */
#define LAYOUT_OPTIONS_H 34
#define LAYOUT_LEFT_W 108
#define LAYOUT_RIGHT_W 200
#define LAYOUT_COLOURS_H 44
#define LAYOUT_STATUS_H 22
#define LAYOUT_PAD 8
#define LAYOUT_TOOL_H 24
#define LAYOUT_ROW_H 24      /* a layer's row in the list */
#define LAYOUT_TOOLS 16u     /* as many as commands.h has tools */
#define LAYOUT_OPTIONS 4u
#define LAYOUT_SWATCHES 24u
#define LAYOUT_LAYER_BUTTONS 7u
#define LAYOUT_DIALOG_SLIDERS 4u /* a dialog's sliders at the most */
#define LAYOUT_STATUS 200u   /* room for the status line's words */
#define LAYOUT_POSITION 32u

enum layout_option { OPTION_SIZE, OPTION_HARDNESS, OPTION_OPACITY, OPTION_TOLERANCE };
enum layout_layer_button { BUTTON_ADD, BUTTON_DUPLICATE, BUTTON_DELETE, BUTTON_RAISE, BUTTON_LOWER, BUTTON_MERGE, BUTTON_FLATTEN };

/* The kinds of thing in the window. Of some there are several (a tool, an
 * option, a layer's row and its eye, a button, a swatch): `index` says which. */
enum layout_part {
    PART_NOTHING,
    PART_TOOL,
    PART_OPTION,
    PART_FILLED,
    PART_EYE,           /* index: the layer */
    PART_LAYER,         /* index: the layer */
    PART_LAYER_OPACITY,
    PART_BLEND,
    PART_LAYER_BUTTON,
    PART_FOREGROUND,
    PART_BACKGROUND,
    PART_SWAP,
    PART_SWATCH,
    PART_CANVAS,        /* the picture's space */
    PART_LAYERS_PANEL,  /* the whole right side: where the wheel scrolls the list */
    PARTS
};

/* The window's size, and what the layers' list shows: how many layers there
 * are and how many of the top ones are scrolled out above it. */
struct layout {
    int32_t width, height;
    uint32_t layers, scroll;
};

struct layout_hit {
    enum layout_part part;
    uint32_t index;
};

/* Where a part stands; no size for a part or an index that is not there (a layer scrolled out of the list). */
struct canvas_rect layout_box(const struct layout *l, enum layout_part part, uint32_t index);

/* The slider inside an option's box, or the layer's opacity box: what a press is measured against. */
struct canvas_rect layout_track(const struct layout *l, enum layout_part part, uint32_t index);

/* What is at (x, y) of the window: the first part there in the order of enum layout_part. */
struct layout_hit layout_hit_at(const struct layout *l, int32_t x, int32_t y);

/* How many layers' rows the list has room for. */
uint32_t layout_rows(const struct layout *l);

/* The scroll that shows layer `active` with the least change from the layout's own, and no empty rows under the bottom layer. */
uint32_t layout_scroll_to(const struct layout *l, uint32_t active);

/* A slider's value for a press at column x of its track, between least and most, and the column its knob stands at for a value. */
int32_t layout_slider_value(struct canvas_rect track, int32_t x, int32_t least, int32_t most);
int32_t layout_slider_knob(struct canvas_rect track, int32_t value, int32_t least, int32_t most);

/* A swatch's colour, straight and opaque; black for one that is not there. */
uint32_t layout_swatch(uint32_t index);

/* A layers' button's word ("Merge down"); "" for one that is not there. */
const char *layout_button_name(uint32_t button);

/* An option's word ("Hardness"), and its least and most; "" and 0 for one that is not there. */
const char *layout_option_name(uint32_t option);
void layout_option_range(uint32_t option, int32_t *least, int32_t *most);

/* ── the dialog ────────────────────────────────────────────────────────── */

enum layout_dialog_part { DIALOG_OUTSIDE, DIALOG_NOTHING, DIALOG_SLIDER, DIALOG_APPLY, DIALOG_CANCEL };

/* A dialog of `sliders` sliders in the middle of the window, its sliders'
 * tracks, and its two buttons (enum layout_dialog_part: Apply, Cancel). */
struct canvas_rect layout_dialog(const struct layout *l, uint32_t sliders);
struct canvas_rect layout_dialog_track(const struct layout *l, uint32_t sliders, uint32_t index);
struct canvas_rect layout_dialog_button(const struct layout *l, uint32_t sliders, enum layout_dialog_part button);

struct layout_dialog_hit {
    enum layout_dialog_part part;
    uint32_t index; /* which slider */
};

/* What of the dialog is at (x, y); a slider is its whole row. */
struct layout_dialog_hit layout_dialog_hit(const struct layout *l, uint32_t sliders, int32_t x, int32_t y);

/* ── the status line ───────────────────────────────────────────────────── */

struct layout_status {
    int32_t width, height; /* the picture's */
    uint32_t zoom;         /* thousandths */
    const char *tool, *layer;
    const char *name;      /* the file's name, or "" for a picture with none yet */
    bool changed;          /* since it was saved */
    const char *note;      /* what the program has to say, or "" */
};

/* The line's words into `out`, which holds LAYOUT_STATUS. */
void layout_status_text(const struct layout_status *status, char *out);

/* Where the pointer is in the picture ("312, 207") into `out`, which holds LAYOUT_POSITION; "" while it is not over it. */
void layout_position_text(bool over, struct draw_point at, char *out);

#endif
