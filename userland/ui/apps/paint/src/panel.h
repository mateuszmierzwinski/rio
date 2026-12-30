/* panel — where everything stands in the paint program's window, and what a
 * press there means (plan E5.2). The window, top to bottom: the menu bar; a
 * strip of tools down the left with the pen's widths and the Filled switch
 * under them, and the picture right of it; a row with the colour in use and
 * the palette; the status line.
 *
 * Also the small tables that belong to those places: the tools' names, the
 * widths, the palette's colours, the keys that are commands, the status
 * line's words. Pure: geometry and text only, so it is tested on the host. */
#ifndef RIO_PAINT_PANEL_H
#define RIO_PAINT_PANEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define PANEL_TOP 48     /* under the window's tab (24) and the menu bar (24) */
#define PANEL_PAD 10
#define PANEL_STRIP_W 96 /* the tools' column */
#define PANEL_WIDTHS 5u
#define PANEL_SWATCHES 20u
#define PANEL_STATUS 160u /* room for the status line's words */
#define PANEL_POSITION 32u

enum panel_tool { TOOL_PENCIL, TOOL_BRUSH, TOOL_ERASER, TOOL_LINE, TOOL_RECTANGLE, TOOL_ELLIPSE, TOOL_FILL, TOOL_PICK, TOOLS };

/* What the menus and the keyboard can ask for. Not 0: a menu item's number. */
enum panel_command {
    COMMAND_NONE,
    COMMAND_NEW,
    COMMAND_OPEN,
    COMMAND_SAVE,
    COMMAND_SAVE_AS,
    COMMAND_CLOSE,
    COMMAND_UNDO,
    COMMAND_REDO,
    COMMAND_CLEAR,
    COMMANDS
};

enum panel_part { PART_NOTHING, PART_TOOL, PART_WIDTH, PART_FILLED, PART_SWATCH, PART_PICTURE };

/* What lies under a point of the window: the part, and which one of its kind
 * (a tool, a width, a swatch). For the picture, x and y are the point in the
 * picture's own pixels. */
struct panel_hit {
    enum panel_part part;
    uint32_t index;
    int32_t x, y;
};

/* A tool's name ("Pencil"); "" for what is no tool. */
const char *panel_tool_name(uint32_t tool);

/* The pen's width of a box in the widths' row: 1, 2, 4, 8, 16; 1 for a box that is not there. */
int32_t panel_width(uint32_t index);

/* How wide a tool draws with that box chosen: the box's width for the brush,
 * the eraser and the three shapes; 1 for the pencil, and for the tools that
 * draw no line at all. */
int32_t panel_pen_width(uint32_t tool, uint32_t index);

/* A swatch's colour, opaque; black for one that is not there. */
canvas_color panel_swatch(uint32_t index);

/* The window's size for a picture of this size (x and y 0). It never gets
 * smaller than the strip and the palette need, whatever the picture. */
struct canvas_rect panel_window(int32_t width, int32_t height);

/* Where the picture is shown, at its own size. */
struct canvas_rect panel_picture_box(int32_t width, int32_t height);

struct canvas_rect panel_tool_box(uint32_t tool);
struct canvas_rect panel_width_box(uint32_t index);
struct canvas_rect panel_filled_box(void);

/* The colour in use, the swatches, and the status line: under a picture of this height. */
struct canvas_rect panel_colour_box(int32_t height);
struct canvas_rect panel_swatch_box(int32_t height, uint32_t index);
struct canvas_rect panel_status_box(int32_t width, int32_t height);

/* What is at (x, y) of the window of a width x height picture. */
struct panel_hit panel_hit_at(int32_t width, int32_t height, int32_t x, int32_t y);

/* The command a key is while Control is held: N, O, S, Z, Y in either case;
 * with Shift too, Z is Redo and S is Save as. COMMAND_NONE for any other. */
enum panel_command panel_shortcut(uint32_t keysym, bool shift);

/* What the status line says. */
struct panel_status {
    int32_t x, y;        /* the pointer, in the picture's pixels */
    bool over;           /* it is over the picture */
    int32_t width, height;
    uint32_t tool;
    uint32_t pen;        /* the widths' box chosen */
    const char *name;    /* the file's name, or "" for a picture with none yet */
    bool changed;        /* since it was saved */
    const char *note;    /* what the program has to say, or "" */
};

/* The line's words into `out`, which holds PANEL_STATUS: the picture's size,
 * the tool (with its width when it draws a line), the file, the note. */
void panel_status_text(const struct panel_status *status, char *out);

/* Where the pointer is in the picture ("312, 207") into `out`, which holds
 * PANEL_POSITION; "" while it is not over the picture. */
void panel_position_text(const struct panel_status *status, char *out);

#endif
