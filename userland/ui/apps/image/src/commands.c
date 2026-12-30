/* commands — see commands.h. */
#include "commands.h"

#include <stddef.h>

static const struct {
    const char *name;
    char letter;
} tools[TOOLS] = {
    [TOOL_SELECT_RECT] = {"Select box", 'r'}, [TOOL_SELECT_ELLIPSE] = {"Select oval", 'e'},
    [TOOL_LASSO] = {"Lasso", 'l'},            [TOOL_WAND] = {"Magic wand", 'w'},
    [TOOL_MOVE] = {"Move", 'm'},              [TOOL_PENCIL] = {"Pencil", 'p'},
    [TOOL_BRUSH] = {"Brush", 'b'},            [TOOL_ERASER] = {"Eraser", 'd'},
    [TOOL_BUCKET] = {"Bucket", 'f'},          [TOOL_GRADIENT] = {"Gradient", 'g'},
    [TOOL_LINE] = {"Line", 'i'},              [TOOL_RECTANGLE] = {"Rectangle", 'u'},
    [TOOL_ELLIPSE] = {"Ellipse", 'o'},        [TOOL_PICKER] = {"Pick colour", 'c'},
    [TOOL_ZOOM] = {"Zoom", 'z'},              [TOOL_PAN] = {"Pan", 'h'},
};

/* A key with the modifiers it needs, and what it asks for. */
static const struct {
    uint32_t keysym;
    bool control, shift;
    uint32_t command;
} keys[] = {
    {'n', true, false, COMMAND_NEW},          {'o', true, false, COMMAND_OPEN},
    {'s', true, false, COMMAND_SAVE},         {'s', true, true, COMMAND_SAVE_AS},
    {'z', true, false, COMMAND_UNDO},         {'z', true, true, COMMAND_REDO},
    {'y', true, false, COMMAND_REDO},         {'a', true, false, COMMAND_SELECT_ALL},
    {'a', true, true, COMMAND_SELECT_NONE},   {'i', true, false, COMMAND_SELECT_INVERT},
    {'c', true, false, COMMAND_COPY},         {'x', true, false, COMMAND_CUT},
    {'v', true, false, COMMAND_PASTE},        {'d', true, false, COMMAND_LAYER_DUPLICATE},
    {'+', false, false, COMMAND_ZOOM_IN},     {'+', false, true, COMMAND_ZOOM_IN},
    {'=', false, false, COMMAND_ZOOM_IN},     {'-', false, false, COMMAND_ZOOM_OUT},
    {'1', false, false, COMMAND_ZOOM_ACTUAL}, {'0', false, false, COMMAND_ZOOM_FIT},
    {COMMAND_KEY_DELETE, false, false, COMMAND_CLEAR},
};

const char *command_tool_name(uint32_t tool) {
    return tool < TOOLS ? tools[tool].name : "";
}

char command_tool_letter(uint32_t tool) {
    return tool < TOOLS ? tools[tool].letter : '\0';
}

/* The tool a letter takes up, as a command; COMMAND_NONE for a letter that is no tool's. */
static uint32_t tool_for(uint32_t keysym) {
    for (uint32_t tool = 0; tool < TOOLS; tool++) {
        if ((uint32_t)tools[tool].letter == keysym) {
            return COMMAND_TOOL + tool;
        }
    }
    return COMMAND_NONE;
}

uint32_t command_for_key(uint32_t keysym, bool control, bool shift) {
    if (keysym >= 'A' && keysym <= 'Z') {
        keysym += 'a' - 'A';
    }
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (keys[i].keysym == keysym && keys[i].control == control && keys[i].shift == shift) {
            return keys[i].command;
        }
    }
    return control ? COMMAND_NONE : tool_for(keysym);
}
