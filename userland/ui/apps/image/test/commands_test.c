/* commands: every tool has a name and a letter of its own, and the keys ask
 * for what the menus say they do — and for nothing else. */
#include "commands.h"

#include <string.h>

#include "check.h"

static void test_the_tools(void) {
    for (uint32_t tool = 0; tool < TOOLS; tool++) {
        CHECK(command_tool_name(tool)[0] != '\0' && command_tool_letter(tool) >= 'a' && command_tool_letter(tool) <= 'z');
        CHECK(command_for_key((uint32_t)command_tool_letter(tool), false, false) == COMMAND_TOOL + tool);
        CHECK(command_for_key((uint32_t)command_tool_letter(tool) - 'a' + 'A', false, true) == COMMAND_TOOL + tool); /* a capital too */
        for (uint32_t other = 0; other < tool; other++) {
            CHECK(command_tool_letter(tool) != command_tool_letter(other));
            CHECK(strcmp(command_tool_name(tool), command_tool_name(other)) != 0);
        }
    }
    CHECK(command_tool_name(TOOLS)[0] == '\0' && command_tool_letter(TOOLS) == '\0');
    CHECK(strcmp(command_tool_name(TOOL_BRUSH), "Brush") == 0 && command_tool_letter(TOOL_BRUSH) == 'b');
}

static void test_keys_with_control(void) {
    CHECK(command_for_key('z', true, false) == COMMAND_UNDO && command_for_key('Z', true, false) == COMMAND_UNDO);
    CHECK(command_for_key('z', true, true) == COMMAND_REDO && command_for_key('Z', true, true) == COMMAND_REDO);
    CHECK(command_for_key('y', true, false) == COMMAND_REDO);
    CHECK(command_for_key('s', true, false) == COMMAND_SAVE && command_for_key('S', true, true) == COMMAND_SAVE_AS);
    CHECK(command_for_key('o', true, false) == COMMAND_OPEN && command_for_key('n', true, false) == COMMAND_NEW);
    CHECK(command_for_key('a', true, false) == COMMAND_SELECT_ALL && command_for_key('a', true, true) == COMMAND_SELECT_NONE);
    CHECK(command_for_key('i', true, false) == COMMAND_SELECT_INVERT);
    CHECK(command_for_key('c', true, false) == COMMAND_COPY && command_for_key('x', true, false) == COMMAND_CUT);
    CHECK(command_for_key('v', true, false) == COMMAND_PASTE && command_for_key('d', true, false) == COMMAND_LAYER_DUPLICATE);
}

static void test_keys_without(void) {
    CHECK(command_for_key('+', false, false) == COMMAND_ZOOM_IN && command_for_key('+', false, true) == COMMAND_ZOOM_IN);
    CHECK(command_for_key('=', false, false) == COMMAND_ZOOM_IN && command_for_key('-', false, false) == COMMAND_ZOOM_OUT);
    CHECK(command_for_key('1', false, false) == COMMAND_ZOOM_ACTUAL && command_for_key('0', false, false) == COMMAND_ZOOM_FIT);
    CHECK(command_for_key(COMMAND_KEY_DELETE, false, false) == COMMAND_CLEAR);
    CHECK(command_for_key('z', false, false) == COMMAND_TOOL + TOOL_ZOOM); /* the letter alone is the tool, not Undo */
    CHECK(command_for_key('c', false, false) == COMMAND_TOOL + TOOL_PICKER);
}

static void test_keys_that_ask_for_nothing(void) {
    CHECK(command_for_key('b', true, false) == COMMAND_NONE); /* Control with a tool's letter is no tool */
    CHECK(command_for_key('q', true, false) == COMMAND_NONE && command_for_key('q', false, false) == COMMAND_NONE);
    CHECK(command_for_key('y', true, true) == COMMAND_NONE && command_for_key('o', true, true) == COMMAND_NONE);
    CHECK(command_for_key(COMMAND_KEY_DELETE, true, false) == COMMAND_NONE);
    CHECK(command_for_key(0, false, false) == COMMAND_NONE && command_for_key(0xffffffffu, true, true) == COMMAND_NONE);
    CHECK(command_for_key(0xff0du, false, false) == COMMAND_NONE && command_for_key(' ', false, false) == COMMAND_NONE);
}

int main(void) {
    RUN(test_the_tools);
    RUN(test_keys_with_control);
    RUN(test_keys_without);
    RUN(test_keys_that_ask_for_nothing);
    return check_failures != 0;
}
