/* commands — what the image editor can be asked to do (plan E5.3): its
 * tools, the commands of its menus, and the keys that ask for either. Names
 * and numbers only. Pure. */
#ifndef RIO_IMAGE_COMMANDS_H
#define RIO_IMAGE_COMMANDS_H

#include <stdbool.h>
#include <stdint.h>

enum tool {
    TOOL_SELECT_RECT,
    TOOL_SELECT_ELLIPSE,
    TOOL_LASSO,
    TOOL_WAND,
    TOOL_MOVE,
    TOOL_PENCIL,
    TOOL_BRUSH,
    TOOL_ERASER,
    TOOL_BUCKET,
    TOOL_GRADIENT,
    TOOL_LINE,
    TOOL_RECTANGLE,
    TOOL_ELLIPSE,
    TOOL_PICKER,
    TOOL_ZOOM,
    TOOL_PAN,
    TOOLS
};

/* Not 0: a menu item's number. */
enum command {
    COMMAND_NONE,
    COMMAND_NEW,
    COMMAND_OPEN,
    COMMAND_SAVE,
    COMMAND_SAVE_AS,
    COMMAND_EXPORT_PNG,
    COMMAND_CLOSE,
    COMMAND_UNDO,
    COMMAND_REDO,
    COMMAND_CUT,
    COMMAND_COPY,
    COMMAND_PASTE,
    COMMAND_CLEAR,
    COMMAND_FILL,
    COMMAND_SELECT_ALL,
    COMMAND_SELECT_NONE,
    COMMAND_SELECT_INVERT,
    COMMAND_LAYER_ADD,
    COMMAND_LAYER_DUPLICATE,
    COMMAND_LAYER_DELETE,
    COMMAND_LAYER_RAISE,
    COMMAND_LAYER_LOWER,
    COMMAND_LAYER_MERGE,
    COMMAND_LAYER_FLATTEN,
    COMMAND_LAYER_SHOW,
    COMMAND_SCALE,
    COMMAND_CANVAS_SIZE,
    COMMAND_CROP,
    COMMAND_TURN_RIGHT,
    COMMAND_TURN_LEFT,
    COMMAND_TURN_HALF,
    COMMAND_FLIP_SIDEWAYS,
    COMMAND_FLIP_UPSIDE_DOWN,
    COMMAND_BRIGHTNESS,
    COMMAND_HUE,
    COMMAND_INVERT,
    COMMAND_DESATURATE,
    COMMAND_LEVELS,
    COMMAND_ZOOM_IN,
    COMMAND_ZOOM_OUT,
    COMMAND_ZOOM_ACTUAL,
    COMMAND_ZOOM_FIT,
    COMMANDS,
    COMMAND_TOOL = 1000 /* COMMAND_TOOL + a tool: that tool taken up */
};

#define COMMAND_KEY_DELETE 0xffffu

/* A tool's name ("Brush"), and the letter that takes it up ('b'); "" and 0 for what is no tool. */
const char *command_tool_name(uint32_t tool);
char command_tool_letter(uint32_t tool);

/* What a key asks for (an X keysym; letters in either case), with Control
 * and Shift held or not: Ctrl+N O S Z Y A I C X V D, Ctrl+Shift+S Z A, and
 * without Control the tools' letters, + = - 1 0 and Delete. COMMAND_NONE for
 * any other. */
uint32_t command_for_key(uint32_t keysym, bool control, bool shift);

#endif
