#include "panel.h"

#include <stdio.h>

#define TOOL_H 26
#define TOOL_STEP 30
#define WIDTH_W 16
#define WIDTH_STEP 20
#define SWATCH 16
#define SWATCH_STEP 18
#define SWATCH_ROW 10u    /* swatches in a row: two rows */
#define PALETTE_H 36
#define STATUS_H 22
#define LEAST_W 420       /* the room right of the strip at the least: the palette and a status line fit */
#define STRIP_H (TOOLS * TOOL_STEP + 8 + TOOL_H + 8 + TOOL_H) /* the tools, the widths, Filled */
#define PICTURE_X (PANEL_PAD + PANEL_STRIP_W + PANEL_PAD)
#define PICTURE_Y (PANEL_TOP + PANEL_PAD)

const char *panel_tool_name(uint32_t tool) {
    static const char *const names[TOOLS] = {"Pencil", "Brush", "Eraser", "Line", "Rectangle", "Ellipse", "Fill", "Pick colour"};
    return tool < TOOLS ? names[tool] : "";
}

int32_t panel_width(uint32_t index) {
    return index < PANEL_WIDTHS ? 1 << index : 1;
}

int32_t panel_pen_width(uint32_t tool, uint32_t index) {
    bool takes_it = tool == TOOL_BRUSH || tool == TOOL_ERASER || tool == TOOL_LINE || tool == TOOL_RECTANGLE || tool == TOOL_ELLIPSE;
    return takes_it ? panel_width(index) : 1;
}

canvas_color panel_swatch(uint32_t index) {
    static const canvas_color colours[PANEL_SWATCHES] = {
        0xff000000u, 0xff4a4a4au, 0xff8c1c13u, 0xffd7263du, 0xfff46036u, 0xfff9c80eu, 0xff2e933cu, 0xff1b998bu, 0xff1565c0u, 0xff5e35b1u,
        0xffffffffu, 0xffb8b8b8u, 0xff8d6e63u, 0xfff4a6b0u, 0xffffcc99u, 0xfffff3b0u, 0xffa8e6a1u, 0xff9be7e0u, 0xff90caf9u, 0xffc5b3e6u};
    return index < PANEL_SWATCHES ? colours[index] : 0xff000000u;
}

/* The room the picture's place takes: the picture's size, or the least the strip and the palette need. */
static int32_t room_w(int32_t width) {
    return width > LEAST_W ? width : LEAST_W;
}

static int32_t room_h(int32_t height) {
    return height > STRIP_H ? height : STRIP_H;
}

/* The row of the colour in use and the palette: its top. */
static int32_t palette_y(int32_t height) {
    return PICTURE_Y + room_h(height) + PANEL_PAD;
}

struct canvas_rect panel_window(int32_t width, int32_t height) {
    return (struct canvas_rect){0, 0, PICTURE_X + room_w(width) + PANEL_PAD, palette_y(height) + PALETTE_H + 6 + STATUS_H + 4};
}

struct canvas_rect panel_picture_box(int32_t width, int32_t height) {
    return (struct canvas_rect){PICTURE_X, PICTURE_Y, width, height};
}

struct canvas_rect panel_tool_box(uint32_t tool) {
    return (struct canvas_rect){PANEL_PAD, PICTURE_Y + (int32_t)tool * TOOL_STEP, PANEL_STRIP_W, TOOL_H};
}

struct canvas_rect panel_width_box(uint32_t index) {
    return (struct canvas_rect){PANEL_PAD + (int32_t)index * WIDTH_STEP, PICTURE_Y + TOOLS * TOOL_STEP + 8, WIDTH_W, TOOL_H};
}

struct canvas_rect panel_filled_box(void) {
    return (struct canvas_rect){PANEL_PAD, PICTURE_Y + TOOLS * TOOL_STEP + 8 + TOOL_H + 8, PANEL_STRIP_W, TOOL_H};
}

struct canvas_rect panel_colour_box(int32_t height) {
    return (struct canvas_rect){PANEL_PAD, palette_y(height), PANEL_STRIP_W, PALETTE_H};
}

struct canvas_rect panel_swatch_box(int32_t height, uint32_t index) {
    return (struct canvas_rect){PICTURE_X + (int32_t)(index % SWATCH_ROW) * SWATCH_STEP,
                                palette_y(height) + (int32_t)(index / SWATCH_ROW) * SWATCH_STEP, SWATCH, SWATCH};
}

struct canvas_rect panel_status_box(int32_t width, int32_t height) {
    return (struct canvas_rect){0, palette_y(height) + PALETTE_H + 6, panel_window(width, height).w, STATUS_H};
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x - r.x < r.w && y - r.y < r.h;
}

/* Box `index` of one kind of the parts that are boxes; the Filled switch is the one of its kind. */
static struct canvas_rect box_of(enum panel_part part, int32_t height, uint32_t index) {
    switch (part) {
    case PART_TOOL: return panel_tool_box(index);
    case PART_WIDTH: return panel_width_box(index);
    case PART_SWATCH: return panel_swatch_box(height, index);
    default: return panel_filled_box();
    }
}

static uint32_t boxes_of(enum panel_part part) {
    switch (part) {
    case PART_TOOL: return TOOLS;
    case PART_WIDTH: return PANEL_WIDTHS;
    case PART_SWATCH: return PANEL_SWATCHES;
    default: return 1;
    }
}

struct panel_hit panel_hit_at(int32_t width, int32_t height, int32_t x, int32_t y) {
    static const enum panel_part boxed[] = {PART_TOOL, PART_WIDTH, PART_SWATCH, PART_FILLED};
    if (inside(panel_picture_box(width, height), x, y)) {
        return (struct panel_hit){PART_PICTURE, 0, x - PICTURE_X, y - PICTURE_Y};
    }
    for (uint32_t p = 0; p < sizeof boxed / sizeof boxed[0]; p++) {
        for (uint32_t i = 0; i < boxes_of(boxed[p]); i++) {
            if (inside(box_of(boxed[p], height, i), x, y)) {
                return (struct panel_hit){boxed[p], i, 0, 0};
            }
        }
    }
    return (struct panel_hit){PART_NOTHING, 0, 0, 0};
}

enum panel_command panel_shortcut(uint32_t keysym, bool shift) {
    switch (keysym | 0x20u) { /* a letter in its small form */
    case 'n': return COMMAND_NEW;
    case 'o': return COMMAND_OPEN;
    case 's': return shift ? COMMAND_SAVE_AS : COMMAND_SAVE;
    case 'z': return shift ? COMMAND_REDO : COMMAND_UNDO;
    case 'y': return COMMAND_REDO;
    default: return COMMAND_NONE;
    }
}

void panel_status_text(const struct panel_status *status, char *out) {
    char pen[16] = "";
    const char *name = status->name[0] != '\0' ? status->name : "Not saved yet";
    if (panel_pen_width(status->tool, status->pen) > 1 || status->tool == TOOL_PENCIL) {
        snprintf(pen, sizeof pen, " %d px", panel_pen_width(status->tool, status->pen));
    }
    snprintf(out, PANEL_STATUS, "%d x %d   %s%s   %.40s%s   %.50s", status->width, status->height, panel_tool_name(status->tool), pen,
             name, status->changed ? " (changed)" : "", status->note);
}

void panel_position_text(const struct panel_status *status, char *out) {
    out[0] = '\0';
    if (status->over) {
        snprintf(out, PANEL_POSITION, "%d, %d", status->x, status->y);
    }
}
