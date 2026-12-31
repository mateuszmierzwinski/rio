/* shortcut_form — a shortcut's words as Details lets them be set (Matt,
 * 2026-12-30: "right click on some_file.lnk file-> details -> and there you
 * set params of link"): four fields, one of them typed into. Pure. */
#ifndef RIO_FILES_SHORTCUT_FORM_H
#define RIO_FILES_SHORTCUT_FORM_H

#include <stdbool.h>
#include <stdint.h>

#include "shortcut.h"

enum shortcut_field { FORM_NAME, FORM_TARGET, FORM_ARGUMENTS, FORM_ICON, FORM_FIELDS };

struct shortcut_form {
    struct shortcut s;
    uint32_t field; /* the one typed into */
};

/* What field `field` is called on the sheet; "" for none such. */
const char *shortcut_form_label(uint32_t field);

/* Field `field`'s text in the form, and its room; NULL for none such. */
char *shortcut_form_value(struct shortcut_form *form, uint32_t field, uint32_t *room);

/* A key: a printable character is added to the field typed into while it
 * fits, BackSpace takes its last away, Tab and Down go to the next field
 * and Up to the one before, round and round. True when the key was the
 * form's. */
bool shortcut_form_key(struct shortcut_form *form, uint32_t keysym);

/* Whether the form can be saved: it has a name, and its target is a full path. */
bool shortcut_form_ready(const struct shortcut_form *form);

/* The file name for a new shortcut called `name`: with ".lnk" after it when
 * it does not end so. Into out (room `room`); false when it does not fit. */
bool shortcut_form_file_name(const char *name, char *out, uint32_t room);

#endif
