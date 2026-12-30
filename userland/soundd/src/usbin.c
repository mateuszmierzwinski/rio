/* usbin — see usbin.h. */
#include "usbin.h"

#include <stdio.h>
#include <string.h>

#define DEVICE_LINE "device: "
#define IDS_LINE "ids: "
#define NAME_LINE "name: "
#define STEM "/dev/mic"

/* The rest of the line at `at` into `out`, whole or not at all. */
static bool value(const char *at, char *out, size_t room) {
    size_t n = strcspn(at, "\n");
    if (n == 0 || n >= room) {
        return false;
    }
    memcpy(out, at, n);
    out[n] = '\0';
    return true;
}

static bool is_microphone(const char *device) {
    size_t stem = strlen(STEM);
    return strncmp(device, STEM, stem) == 0 && device[stem] >= '0' && device[stem] <= '9' && device[stem + 1u] == '\0';
}

static bool ids_ok(const char *ids) {
    for (uint32_t i = 0; i < 9u; i++) {
        bool hex = (ids[i] >= '0' && ids[i] <= '9') || (ids[i] >= 'a' && ids[i] <= 'f');
        if (i == 4u ? ids[i] != ':' : !hex) {
            return false;
        }
    }
    return ids[9] == '\0';
}

/* The line after `line`, when it begins with `head`: what follows the head; else NULL. */
static const char *next_with(const char **line, const char *head) {
    const char *next = strchr(*line, '\n');
    if (next == NULL || strncmp(next + 1, head, strlen(head)) != 0) {
        return NULL;
    }
    *line = next + 1;
    return next + 1 + strlen(head);
}

/* One input from its `device:` line: its ids and its name from the lines after. */
static bool input_at(const char *line, struct usbin *out) {
    char name[USBIN_NAME] = "";
    const char *ids, *named;
    *out = (struct usbin){0};
    if (strncmp(line, DEVICE_LINE, strlen(DEVICE_LINE)) != 0 || !value(line + strlen(DEVICE_LINE), out->device, sizeof out->device) ||
        !is_microphone(out->device)) {
        return false;
    }
    ids = next_with(&line, IDS_LINE);
    if (ids != NULL && (!value(ids, out->ids, sizeof out->ids) || !ids_ok(out->ids))) {
        out->ids[0] = '\0';
    }
    named = ids != NULL ? next_with(&line, NAME_LINE) : NULL;
    if (named != NULL && value(named, name, sizeof name) && strcmp(name, "-") != 0) {
        snprintf(out->name, sizeof out->name, "%s", name);
    } else {
        snprintf(out->name, sizeof out->name, out->ids[0] != '\0' ? "USB microphone (%s)" : "USB microphone", out->ids);
    }
    return true;
}

uint32_t usbin_list(const char *list, struct usbin *out, uint32_t max) {
    uint32_t n = 0;
    for (const char *at = list; at != NULL && n < max; at = strchr(at, '\n')) {
        at += at != list ? 1 : 0;
        n += input_at(at, &out[n]) ? 1u : 0u;
    }
    return n;
}

uint32_t usbin_chosen(const struct usbin *inputs, uint32_t count, const char *choice) {
    size_t n = choice != NULL ? strcspn(choice, "\n") : 0;
    for (uint32_t i = 0; i < count && n != 0; i++) {
        if (strlen(inputs[i].ids) == n && strncmp(inputs[i].ids, choice, n) == 0) {
            return i;
        }
    }
    return 0;
}

bool usbin_choice(const struct usbin *input, char *out, size_t room) {
    int n = ids_ok(input->ids) ? snprintf(out, room, "%s\n", input->ids) : -1;
    return n > 0 && (size_t)n < room;
}
