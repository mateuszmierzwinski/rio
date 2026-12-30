#include "shotname.h"

#include <stdio.h>

/* Whether a text made by snprintf (its answer `n`) came out whole in `room` bytes; cut short, `out` is emptied. */
static bool whole(int n, char *out, size_t room) {
    if (n > 0 && (size_t)n < room) {
        return true;
    }
    if (room > 0) {
        out[0] = '\0';
    }
    return false;
}

static const char *home_or_default(const char *home) {
    return home != NULL && home[0] == '/' ? home : SHOT_HOME_DEFAULT;
}

bool shot_pictures_folder(const char *home, char *out, size_t room) {
    return whole(snprintf(out, room, "%s/Pictures", home_or_default(home)), out, room);
}

bool shot_folder(const char *home, char *out, size_t room) {
    return whole(snprintf(out, room, "%s/Pictures/Screenshots", home_or_default(home)), out, room);
}

static bool between(int value, int least, int most) {
    return value >= least && value <= most;
}

/* Whether the fields are a date and a time of day a calendar has (a leap second counts). */
static bool is_calendar_time(const struct tm *when) {
    return between(when->tm_year, 70, 9999 - 1900) && between(when->tm_mon, 0, 11) && between(when->tm_mday, 1, 31) &&
           between(when->tm_hour, 0, 23) && between(when->tm_min, 0, 59) && between(when->tm_sec, 0, 60);
}

bool shot_name(const struct tm *when, uint32_t number, char *out, size_t room) {
    char numbered[16] = "";
    if (when == NULL || !is_calendar_time(when) || number < 1 || number > SHOT_NUMBER_MAX) {
        return whole(0, out, room);
    }
    if (number > 1) {
        snprintf(numbered, sizeof numbered, " (%u)", (unsigned)number);
    }
    return whole(snprintf(out, room, "Screenshot %04d-%02d-%02d at %02d.%02d.%02d%s.png", when->tm_year + 1900, when->tm_mon + 1,
                          when->tm_mday, when->tm_hour, when->tm_min, when->tm_sec, numbered),
                 out, room);
}

bool shot_path(const char *folder, const struct tm *when, uint32_t number, char *out, size_t room) {
    char name[64];
    if (folder == NULL || !shot_name(when, number, name, sizeof name)) {
        return whole(0, out, room);
    }
    return whole(snprintf(out, room, "%s/%s", folder, name), out, room);
}
