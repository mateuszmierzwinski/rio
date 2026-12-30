#include "tools.h"

#include <stddef.h>

const char *tools_path(const char *override, const char *builtin) {
    return override != NULL && override[0] == '/' && override[1] != '\0' ? override : builtin;
}
