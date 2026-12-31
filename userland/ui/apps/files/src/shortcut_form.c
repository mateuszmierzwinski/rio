#include "shortcut_form.h"

#include <stdio.h>
#include <string.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_TAB 0xff09u
#define KEY_UP 0xff52u
#define KEY_DOWN 0xff54u

const char *shortcut_form_label(uint32_t field) {
    static const char *const labels[FORM_FIELDS] = {"Name", "Program", "Arguments", "Icon"};
    return field < FORM_FIELDS ? labels[field] : "";
}

char *shortcut_form_value(struct shortcut_form *form, uint32_t field, uint32_t *room) {
    char *const values[FORM_FIELDS] = {form->s.name, form->s.target, form->s.arguments, form->s.icon};
    const uint32_t rooms[FORM_FIELDS] = {SHORTCUT_NAME, SHORTCUT_TARGET, SHORTCUT_ARGUMENTS, SHORTCUT_ICON};
    if (field >= FORM_FIELDS) {
        return NULL;
    }
    *room = rooms[field];
    return values[field];
}

/* A character typed, or the last taken away, in the field typed into. */
static void edit(struct shortcut_form *form, uint32_t keysym) {
    uint32_t room = 0;
    char *text = shortcut_form_value(form, form->field, &room);
    size_t n = text != NULL ? strlen(text) : 0u;
    if (text == NULL) {
        return;
    }
    if (keysym == KEY_BACKSPACE) {
        text[n > 0u ? n - 1u : 0u] = '\0';
    } else if (n + 1u < room) {
        text[n] = (char)keysym, text[n + 1u] = '\0';
    }
}

bool shortcut_form_key(struct shortcut_form *form, uint32_t keysym) {
    if (keysym == KEY_TAB || keysym == KEY_DOWN) {
        form->field = (form->field + 1u) % FORM_FIELDS;
    } else if (keysym == KEY_UP) {
        form->field = (form->field + FORM_FIELDS - 1u) % FORM_FIELDS;
    } else if (keysym == KEY_BACKSPACE || (keysym >= 0x20u && keysym <= 0x7eu)) {
        edit(form, keysym);
    } else {
        return false;
    }
    return true;
}

bool shortcut_form_ready(const struct shortcut_form *form) {
    return form->s.name[0] != '\0' && form->s.target[0] == '/' && form->s.target[1] != '\0';
}

bool shortcut_form_file_name(const char *name, char *out, uint32_t room) {
    int n = snprintf(out, room, "%s%s", name, shortcut_is(name) ? "" : SHORTCUT_ENDING);
    return name[0] != '\0' && n > 0 && (uint32_t)n < room;
}
