/* soundout — see soundout.h. */
#include "soundout.h"

#include <stdio.h>
#include <string.h>

#define DEVICE_LINE "device: "
#define IDS_LINE "ids: "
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
    char ids[16] = "";
    const char *next = strchr(line, '\n');
    if (!line_value(line + strlen(DEVICE_LINE), out->device, sizeof out->device) || !soundout_is_device(out->device)) {
        return false;
    }
    if (next != NULL && strncmp(next + 1, IDS_LINE, strlen(IDS_LINE)) == 0) {
        (void)line_value(next + 1 + strlen(IDS_LINE), ids, sizeof ids);
    }
    snprintf(out->name, sizeof out->name, ids[0] != '\0' ? "USB sound device (%s)" : "USB sound device", ids);
    return true;
}

uint32_t soundout_list(const char *kernel_text, struct soundout *out, uint32_t max) {
    uint32_t n = 0;
    if (max == 0) {
        return 0;
    }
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

void soundout_chosen(const char *conf_text, char device[SOUNDOUT_DEVICE]) {
    const char *args = conf_text != NULL ? strstr(conf_text, "\nSOUNDD_ARGS=") : NULL;
    const char *flag;
    char named[SOUNDOUT_DEVICE] = "";
    if (args == NULL && conf_text != NULL && strncmp(conf_text, "SOUNDD_ARGS=", 12) == 0) {
        args = conf_text; /* the file's first line */
    }
    flag = args != NULL ? strstr(args, " -d ") : NULL; /* in the options, not in a comment above them */
    if (flag != NULL) {
        size_t n = strcspn(flag + 4, " \"\n");
        if (n < sizeof named) {
            memcpy(named, flag + 4, n);
            named[n] = '\0';
        }
    }
    snprintf(device, SOUNDOUT_DEVICE, "%s", soundout_is_device(named) ? named : SOUNDOUT_JACK);
}

bool soundout_conf(const char *device, char *out, size_t room) {
    int n;
    if (!soundout_is_device(device)) {
        return false;
    }
    n = snprintf(out, room,
                 "# soundd's options. -x: programs' streams (not the test tone); -D: until\n"
                 "# stopped. -d names another device than /dev/pcm0 (System Settings, Sound,\n"
                 "# writes it), -a another chain (soundd -h lists them).\n"
                 "SOUNDD_ARGS=\"-x -D%s%s\"\n",
                 strcmp(device, SOUNDOUT_JACK) == 0 ? "" : " -d ", strcmp(device, SOUNDOUT_JACK) == 0 ? "" : device);
    return n > 0 && (size_t)n < room;
}
