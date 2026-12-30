/* app — the image editor's window as its own files share it (plan E5.3):
 * the one state, and what each file does for the others. image_main.c takes
 * the events; app_doc.c keeps the document, its buffers and the steps back;
 * app_edit.c does the menus' commands; app_tools.c the tools on the picture;
 * app_dialog.c the dialogs of sliders; app_files.c opens and saves;
 * app_draw.c draws the window.
 *
 * What is worked out with no window is elsewhere and tested on the host:
 * layers.h, select.h, tools.h, transform.h, adjust.h, undo.h, rimg.h,
 * pngout.h, zoom.h, layout.h, commands.h. */
#ifndef RIO_IMAGE_APP_H
#define RIO_IMAGE_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "adjust.h"
#include "canvas.h"
#include "commands.h"
#include "draw.h"
#include "layers.h"
#include "layout.h"
#include "select.h"
#include "text.h"
#include "tools.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"
#include "undo.h"
#include "view.h"
#include "zoom.h"

#define APP_TEXT 13.0f /* the size of the window's words */
#define APP_WHITE 0xffffffffu
#define APP_BLACK 0xff000000u

/* The keys that are no letters (X keysyms, as the desktop sends them). */
#define KEY_TAB 0xff09u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u
#define KEY_CONTROL_L 0xffe3u
#define KEY_CONTROL_R 0xffe4u

enum dialog_kind { DIALOG_CLOSED, DIALOG_NEW, DIALOG_SCALE, DIALOG_CANVAS_SIZE, DIALOG_FOREGROUND, DIALOG_BACKGROUND, DIALOG_ADJUST, DIALOG_KINDS };

/* The dialog of sliders that is open over the window, if one is. */
struct dialog {
    uint32_t kind;   /* an enum dialog_kind */
    const char *title;
    uint32_t count;  /* sliders */
    struct adjust_setting setting[LAYOUT_DIALOG_SLIDERS];
    int32_t value[LAYOUT_DIALOG_SLIDERS];
    uint32_t focus;  /* the slider the arrow keys move */
    bool sliding;    /* the button went down on a slider and is still down */
    uint32_t adjust; /* DIALOG_ADJUST: the enum adjust_kind */
};

struct app {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct ui_popup popup;          /* the right-click menu */
    struct document doc;
    struct selection selection;
    struct undo undo;
    uint32_t *flat;                 /* what is seen of the document, straight, its size */
    uint32_t *before;               /* the active layer as it was when the operation under way began */
    struct canvas cover;            /* how much a stroke under way covers each pixel (tools.h) */
    struct view view;
    uint32_t layer_scroll;          /* layers scrolled out above the list */
    uint32_t tool;                  /* an enum tool */
    int32_t option[LAYOUT_OPTIONS]; /* size, hardness, opacity, tolerance */
    bool filled;                    /* rectangles and ellipses with their inside */
    uint32_t foreground, background; /* straight */
    bool working;                   /* the button went down on the picture and is still down */
    struct draw_point anchor, last; /* where the tool began and where it has got to, in the picture */
    struct canvas_rect touched;     /* the part of the layer the operation under way changed */
    struct canvas_rect previewed;   /* the part the shape being dragged out last covered */
    struct selection selection_before; /* the selection when a selecting or moving tool began */
    enum select_mode select_mode;
    struct draw_point lasso[SELECT_POINTS_MAX];
    size_t lasso_points;
    enum layout_part slid;          /* the slider of the window being dragged, or PART_NOTHING */
    uint32_t slid_index;
    struct dialog dialog;
    uint32_t *clip;                 /* what was copied, and where it was */
    struct canvas_rect clip_area;
    struct draw_point pointer;      /* in the picture's pixels */
    bool over;                      /* the pointer is over the picture */
    int32_t at_x, at_y;             /* the pointer in the window */
    int32_t held_x, held_y;         /* where it was when the Pan tool last moved the picture */
    uint32_t buttons;               /* the pointer's, at the last event */
    bool control, shift;            /* held now */
    char path[512];                 /* the picture's file, or "" */
    bool changed;                   /* since it was saved or opened */
    char note[96];
    bool closing;                   /* File, Close was chosen */
    bool stale;                     /* the whole window is to be drawn again */
    bool status_stale;              /* the status line is */
    struct canvas_rect recompose;   /* the part of the document whose composite is out of date */
    struct canvas_rect show;        /* the part of the document to show again */
};

extern struct app s;

/* ── image_main.c ──────────────────────────────────────────────────────── */

/* A command done by its number (commands.h): a menu's item, a key, a button of the window. */
void app_run(uint32_t command);

/* ── app_doc.c: the document in the program ────────────────────────────── */

/* What the program has to say, for the status line. */
void app_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* A path's last part: the file's name without its folders. */
const char *app_leaf(const char *path);

/* The window's layout as it is now, and the space of it the picture has. */
struct layout app_layout(void);
struct canvas_rect app_space(void);

/* The active layer as the tools work on it: its pixels, `before`, the selection. */
struct tools_target app_target(void);

/* The whole picture, and the part of it an operation acts on: the selection's bounds, or all of it with nothing selected. */
struct canvas_rect app_whole(void);
struct canvas_rect app_selected_area(void);

/* A document takes the place of the one there (it is given away): the
 * steps back begin again, the selection is none, the view fits. `path` is
 * its file, or "". False, with `fresh` freed, with no memory for it. */
bool app_adopt(struct document *fresh, const char *path);

/* A white picture of this size takes the place of the one there. False when it is past the limits or there is no memory. */
bool app_start_blank(int32_t width, int32_t height);

/* After the document's size or layers may have changed: the buffers and the
 * selection are made its size, the view and the layers' list follow, and
 * everything is shown again. False with no memory: the note says so and the
 * last step is taken back, and when that cannot be either the program closes. */
bool app_refit(void);

/* The picture changed in `area`: its composite is made again there and shown. */
void app_changed_pixels(struct canvas_rect area);
void app_changed_everything(void);

/* The active layer copied to `before`: an operation on its pixels begins. */
void app_begin_change(void);

/* The operation that began is one step back: `area` is what it changed,
 * `selection_before` the selection as it was when it moved that too, else NULL. */
void app_keep_change(struct canvas_rect area, const struct selection *selection_before);

/* The active layer made what it was when the operation began. */
void app_drop_change(void);

/* Before the layers, the selection alone, or the active layer's look change: one step back kept. */
void app_keep_document(void);
void app_keep_selection(void);
void app_keep_look(uint32_t layer);

/* ── app_edit.c: the commands ──────────────────────────────────────────── */

/* What does each command of the Edit, Select, Layer, Image, Colours and View menus; NULL for a command that is not theirs. */
typedef void app_command(void);
app_command *app_edit_command(uint32_t command);

/* The whole picture changed in size or direction (transform.h), kept as a step back; said when it cannot be. */
struct transform;
void app_transform(const struct transform *t);

/* The zoom set, the point of the picture under window point (x, y) kept there. */
void app_zoom_to(uint32_t zoom, int32_t x, int32_t y);

/* ── app_tools.c: the tools on the picture ─────────────────────────────── */

/* The button went down on the picture at `at`, moved there held, and was let go. */
void app_tool_press(struct draw_point at);
void app_tool_drag(struct draw_point to);
void app_tool_release(void);

/* ── app_dialog.c: the dialogs of sliders ──────────────────────────────── */

/* A dialog opened; for DIALOG_ADJUST `adjust` is the enum adjust_kind. */
void app_dialog_open(enum dialog_kind kind, uint32_t adjust);

/* The colour a colours' dialog's sliders stand at, straight. */
uint32_t app_dialog_colour(void);

/* A pointer event and a key while a dialog is open (`fresh`: the buttons that just went down). */
void app_dialog_pointer(const struct window_event *ev, uint32_t fresh);
void app_dialog_key(uint32_t keysym);

/* ── app_files.c: opening and saving ───────────────────────────────────── */

/* A picture file (.rimg, PNG, JPEG) opened in place of the document; said in the status line when it cannot be. */
void app_open_path(const char *path);

/* File's Open, Save, Save as and Export PNG. */
void app_open(void);
void app_save(void);
void app_save_as(void);
void app_export_png(void);

/* ── app_draw.c: the window's picture ──────────────────────────────────── */

/* What is out of date is drawn again and shown: everything, or only the part of the picture that changed, or the status line. */
void app_draw(void);

#endif
