/* fader — see fader.h. */
#include "fader.h"

#include <string.h>

#define DOTS "..."
#define DOTS_BYTES 3u

uint32_t fader_clamp(int64_t level) {
    if (level < 0) {
        return 0;
    }
    return level > (int64_t)FADER_LEVEL_MAX ? FADER_LEVEL_MAX : (uint32_t)level;
}

int32_t fader_knob_y(struct fader_track t, uint32_t level) {
    int64_t below_top = (int64_t)(FADER_LEVEL_MAX - fader_clamp(level)) * t.height;
    if (t.height <= 0) {
        return t.top;
    }
    return t.top + (int32_t)((below_top + FADER_LEVEL_MAX / 2u) / FADER_LEVEL_MAX);
}

uint32_t fader_level_at(struct fader_track t, int32_t y) {
    int64_t above_foot = (int64_t)t.top + t.height - y;
    if (t.height <= 0 || above_foot <= 0) {
        return 0;
    }
    return fader_clamp((above_foot * FADER_LEVEL_MAX + t.height / 2) / t.height);
}

uint32_t fader_wheel(uint32_t level, bool up) {
    int64_t step = up ? (int64_t)FADER_WHEEL_STEP : -(int64_t)FADER_WHEEL_STEP;
    return fader_clamp((int64_t)fader_clamp(level) + step);
}

uint32_t fader_mute_toggle(struct fader_mute *m, uint32_t level) {
    if (m->muted) {
        m->muted = false;
        return fader_clamp(m->kept);
    }
    m->muted = true;
    m->kept = fader_clamp(level);
    return 0;
}

void fader_mute_follow(struct fader_mute *m, uint32_t level) {
    if (level != 0) {
        m->muted = false;
    }
}

struct fader_layout fader_lay_out(uint32_t count, int32_t width) {
    uint32_t fit = width >= FADER_PITCH_MIN ? (uint32_t)(width / FADER_PITCH_MIN) : 0;
    struct fader_layout l = {.shown = count < fit ? count : fit};
    l.hidden = count - l.shown;
    if (l.shown == 0) {
        return l;
    }
    l.pitch = width / (int32_t)l.shown;
    l.pitch = l.pitch > FADER_PITCH_MAX ? FADER_PITCH_MAX : l.pitch;
    l.pitch = l.hidden != 0 ? FADER_PITCH_MIN : l.pitch;
    return l;
}

/* How many of the first `bytes` bytes of `name` can be kept without cutting a UTF-8 character in two. */
static size_t whole_characters(const char *name, size_t bytes) {
    while (bytes > 0 && ((unsigned char)name[bytes] & 0xc0u) == 0x80u) {
        bytes--;
    }
    return bytes;
}

/* `bytes` bytes of `name` into `out` with a NUL after them, control characters as '?'. */
static void copy_shown(const char *name, size_t bytes, char *out) {
    for (size_t i = 0; i < bytes; i++) {
        unsigned char ch = (unsigned char)name[i];
        out[i] = ch < 0x20u || ch == 0x7fu ? '?' : (char)ch;
    }
    out[bytes] = '\0';
}

void fader_label(const char *name, uint32_t chars, char out[FADER_LABEL_ROOM]) {
    size_t length = name != NULL ? strlen(name) : 0;
    size_t room = chars < FADER_LABEL_ROOM - 1u ? chars : FADER_LABEL_ROOM - 1u;
    size_t kept;
    if (length <= room) {
        copy_shown(name, length, out);
        return;
    }
    if (room <= DOTS_BYTES) {
        copy_shown(name, whole_characters(name, room), out);
        return;
    }
    kept = whole_characters(name, room - DOTS_BYTES);
    copy_shown(name, kept, out);
    memcpy(out + kept, DOTS, DOTS_BYTES + 1u);
}
