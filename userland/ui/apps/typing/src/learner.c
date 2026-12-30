#include "learner.h"

#include <stddef.h>
#include <string.h>

bool learner_character_ok(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
}

bool learner_name_ok(const char *name) {
    size_t length = 0;
    if (name == NULL) {
        return false;
    }
    while (length <= LEARNER_NAME_MAX && name[length] != '\0') {
        if (!learner_character_ok(name[length])) {
            return false;
        }
        length++;
    }
    return length >= 1u && length <= LEARNER_NAME_MAX;
}

bool learner_name_type(char *name, char ch) {
    size_t length = strnlen(name, LEARNER_NAME_ROOM);
    if (!learner_character_ok(ch) || length >= LEARNER_NAME_MAX) {
        return false;
    }
    name[length] = ch;
    name[length + 1u] = '\0';
    return true;
}

bool learner_name_erase(char *name) {
    size_t length = strnlen(name, LEARNER_NAME_ROOM);
    if (length == 0 || length >= LEARNER_NAME_ROOM) {
        return false;
    }
    name[length - 1u] = '\0';
    return true;
}
