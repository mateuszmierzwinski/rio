/* learner: a learner's name. Letters and digits only, one to sixteen of
 * them, so a name is never a path, a line of a file or anything else but a
 * name. Pure. */
#ifndef RIO_TYPING_LEARNER_H
#define RIO_TYPING_LEARNER_H

#include <stdbool.h>

#define LEARNER_NAME_MAX 16u
#define LEARNER_NAME_ROOM (LEARNER_NAME_MAX + 1u)
#define LEARNER_DEFAULT "Learner"

/* Whether a character may stand in a name: an English letter or a digit. */
bool learner_character_ok(char ch);

/* Whether the text is a name: 1 to LEARNER_NAME_MAX letters and digits. False for NULL. */
bool learner_name_ok(const char *name);

/* A character typed at the end of a name being written, in LEARNER_NAME_ROOM
 * bytes. False, with the name as it was, for a character that may not
 * stand in one or when the name is full. */
bool learner_name_type(char *name, char ch);

/* The last character taken off. False for a name already empty. */
bool learner_name_erase(char *name);

#endif
