#include "printersconf.h"

#include <stdio.h>
#include <string.h>

bool printersconf_name_ok(const char *name) {
    size_t n = strlen(name);
    if (n == 0 || n >= PRINTER_NAME) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) {
            return false;
        }
    }
    return true;
}

/* Whether an address has nothing in it but what is printed and is no space. */
static bool plain(const char *text) {
    for (const char *c = text; *c != '\0'; c++) {
        if ((unsigned char)*c <= ' ' || *c == 0x7f) {
            return false;
        }
    }
    return text[0] != '\0';
}

bool printersconf_address(const char *typed, char *out) {
    bool whole = strncmp(typed, "ipp://", 6) == 0 || strncmp(typed, "http://", 7) == 0;
    int n;
    if (!plain(typed) || strstr(typed, "://") != (whole ? strchr(typed, ':') : NULL)) {
        return false;
    }
    n = whole ? snprintf(out, PRINTER_ADDRESS, "%s", typed) : snprintf(out, PRINTER_ADDRESS, "ipp://%s/ipp/print", typed);
    return n > 0 && n < (int)PRINTER_ADDRESS;
}

/* One line of the file taken into the printers, when it is one of the two kinds. */
static void take_a_line(struct printersconf *conf, const char *line) {
    struct printer p;
    char name[PRINTER_NAME];
    if (sscanf(line, "default=%63s", name) == 1 && printersconf_name_ok(name)) {
        snprintf(conf->chosen, sizeof conf->chosen, "%s", name);
        return;
    }
    if (conf->printers < PRINTERS_MOST && sscanf(line, "printer=%63s %15s %127s", p.name, p.driver, p.address) == 3 &&
        printersconf_name_ok(p.name) && plain(p.address)) {
        conf->printer[conf->printers++] = p;
    }
}

struct printersconf printersconf_parse(const char *text, size_t length) {
    struct printersconf conf = {0};
    char line[PRINTER_NAME + PRINTER_DRIVER + PRINTER_ADDRESS + 16u];
    size_t at = 0;
    while (at < length) {
        size_t end = at;
        while (end < length && text[end] != '\n') {
            end++;
        }
        if (end - at < sizeof line) {
            memcpy(line, text + at, end - at);
            line[end - at] = '\0';
            take_a_line(&conf, line);
        }
        at = end + 1u;
    }
    return conf;
}
