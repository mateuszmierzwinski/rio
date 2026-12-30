#include "fmt.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define YEAR_10000 253402300800ll /* the first second of the year 10000 */
#define ELLIPSIS "\xe2\x80\xa6"

void fmt_size(uint64_t bytes, char *out, size_t room) {
    static const char *const units[] = {"KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    uint64_t whole = bytes, tenth = 0;
    size_t unit = 0;
    if (bytes < 1024u) {
        snprintf(out, room, "%u B", (unsigned)bytes);
        return;
    }
    while (whole >= 1024u) {
        tenth = (whole % 1024u) * 10u / 1024u;
        whole /= 1024u;
        unit++;
    }
    snprintf(out, room, "%u.%u %s", (unsigned)whole, (unsigned)tenth, units[unit - 1u]);
}

void fmt_date(int64_t seconds, char *out, size_t room) {
    time_t when = (time_t)seconds;
    struct tm local;
    if (room == 0) {
        return;
    }
    out[0] = '\0';
    if (seconds <= 0 || seconds >= YEAR_10000 || localtime_r(&when, &local) == NULL) {
        return;
    }
    if (strftime(out, room, "%Y-%m-%d %H:%M", &local) == 0) {
        out[0] = '\0';
    }
}

const char *fmt_type(uint8_t type) {
    static const char *const words[] = {"File", "Folder", "Link", "Special"};
    return words[type < 3u ? type : 3u];
}

void fmt_cut(char *text, size_t keep) {
    if (strlen(text) <= keep) {
        return;
    }
    while (keep > 0 && ((unsigned char)text[keep] & 0xc0u) == 0x80u) {
        keep--;
    }
    memcpy(text + keep, ELLIPSIS, sizeof ELLIPSIS);
}
