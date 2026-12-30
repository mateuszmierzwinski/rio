#include "status.h"

#include <stdio.h>

void status_format(const struct status_facts *facts, char *out, size_t room) {
    snprintf(out, room, "%u:%u     Sel %u     %s     Wrap %s     %s", facts->line, facts->column, facts->selected, facts->language,
             facts->wrap ? "on" : "off", facts->endings);
}
