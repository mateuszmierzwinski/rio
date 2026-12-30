/* soundout — see soundout.h. */
#include "soundout.h"

#include <stdio.h>
#include <string.h>

#define DEVICE_LINE "device: "
#define IDS_LINE "ids: "
#define NAME_LINE "name: "
#define STEM "/dev/pcm"

bool soundout_is_device(const char *device) {
    size_t stem = strlen(STEM);
    return device != NULL && strncmp(device, STEM, stem) == 0 && device[stem] >= '0' && device[stem] <= '9' &&
           device[stem + 1u] == '\0';
}

/* The text of the line starting at `at`, up to its end, copied whole or not at all. */
static bool line_value(const char *at, char *out, size_t room) {
    size_t n = strcspn(at, "\n");
    if (n == 0 || n >= room) {
        return false;
    }
    memcpy(out, at, n);
    out[n] = '\0';
    return true;
}

/* One USB device from its `device:` line at `line`: its name made from the `ids:` line after it. */
static bool usb_output(const char *line, struct soundout *out) {
    char ids[16] = "", name[SOUNDOUT_NAME] = "";
    const char *next = strchr(line, '\n'), *after;
    if (!line_value(line + strlen(DEVICE_LINE), out->device, sizeof out->device) || !soundout_is_device(out->device)) {
        return false;
    }
    out->ids[0] = '\0';
    if (next != NULL && strncmp(next + 1, IDS_LINE, strlen(IDS_LINE)) == 0) {
        (void)line_value(next + 1 + strlen(IDS_LINE), ids, sizeof ids);
        if (strlen(ids) < sizeof out->ids) {
            memcpy(out->ids, ids, strlen(ids) + 1u); /* whole, or not at all */
        }
        after = strchr(next + 1, '\n');
        if (after != NULL && strncmp(after + 1, NAME_LINE, strlen(NAME_LINE)) == 0) {
            (void)line_value(after + 1 + strlen(NAME_LINE), name, sizeof name);
        }
    }
    if (name[0] != '\0' && strcmp(name, "-") != 0) {
        snprintf(out->name, sizeof out->name, "%s", name); /* the device's own name, when it gives one */
    } else {
        snprintf(out->name, sizeof out->name, ids[0] != '\0' ? "USB sound device (%s)" : "USB sound device", ids);
    }
    return true;
}

uint32_t soundout_list(const char *kernel_text, struct soundout *out, uint32_t max) {
    uint32_t n = 0;
    if (max == 0) {
        return 0;
    }
    out[n].ids[0] = '\0';
    snprintf(out[n].device, sizeof out[n].device, "%s", SOUNDOUT_JACK);
    snprintf(out[n].name, sizeof out[n].name, "Headphone jack");
    n++;
    for (const char *at = kernel_text; at != NULL && n < max; at = strchr(at, '\n')) {
        at += at != kernel_text ? 1 : 0;
        if (strncmp(at, DEVICE_LINE, strlen(DEVICE_LINE)) == 0 && usb_output(at, &out[n])) {
            n++;
        }
    }
    return n;
}

/* Whether `ids` is four hexadecimal digits, a colon and four more. */
static bool ids_ok(const char *ids) {
    for (uint32_t i = 0; i < 9u; i++) {
        bool hex = (ids[i] >= '0' && ids[i] <= '9') || (ids[i] >= 'a' && ids[i] <= 'f');
        if (i == 4u ? ids[i] != ':' : !hex) {
            return false;
        }
    }
    return ids[9] == '\0';
}

/* The word after `flag` (" -d ", " -u ") in soundd's options line of the file; "" without. */
static void option_of(const char *conf_text, const char *flag, char *out, size_t room) {
    const char *args = conf_text != NULL ? strstr(conf_text, "\nSOUNDD_ARGS=") : NULL;
    const char *at;
    out[0] = '\0';
    if (args == NULL && conf_text != NULL && strncmp(conf_text, "SOUNDD_ARGS=", 12) == 0) {
        args = conf_text; /* the file's first line */
    }
    at = args != NULL ? strstr(args, flag) : NULL; /* in the options, not in a comment above them */
    if (at != NULL) {
        size_t n = strcspn(at + strlen(flag), " \"\n");
        if (n < room) {
            memcpy(out, at + strlen(flag), n);
            out[n] = '\0';
        }
    }
}

uint32_t soundout_chosen(const char *conf_text, const struct soundout *outputs, uint32_t count) {
    char ids[SOUNDOUT_IDS], device[SOUNDOUT_DEVICE];
    option_of(conf_text, " -u ", ids, sizeof ids);
    option_of(conf_text, " -d ", device, sizeof device);
    for (uint32_t i = 1; i < count; i++) {
        if (ids[0] != '\0' ? strcmp(outputs[i].ids, ids) == 0 : strcmp(outputs[i].device, device) == 0) {
            return i;
        }
    }
    return 0;
}

bool soundout_conf(const struct soundout *o, char *out, size_t room) {
    bool jack = strcmp(o->device, SOUNDOUT_JACK) == 0, by_ids = !jack && ids_ok(o->ids);
    int n;
    if (!soundout_is_device(o->device)) {
        return false;
    }
    n = snprintf(out, room,
                 "# soundd's options. -x: programs' streams (not the test tone); -D: until\n"
                 "# stopped. -u names a USB sound device by its ids, -d any device by its\n"
                 "# path (System Settings, Sound, writes them). The 3D effect is kept in\n"
                 "# /etc/rio/sound-effect.conf.\n"
                 "SOUNDD_ARGS=\"-x -D%s%s\"\n",
                 jack ? "" : (by_ids ? " -u " : " -d "), jack ? "" : (by_ids ? o->ids : o->device));
    return n > 0 && (size_t)n < room;
}
