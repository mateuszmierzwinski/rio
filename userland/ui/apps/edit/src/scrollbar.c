#include "scrollbar.h"

int32_t scrollbar_furthest(const struct scrollbar *s) {
    return s->total > s->shown ? s->total - s->shown : 0;
}

int32_t scrollbar_clamp(const struct scrollbar *s, int32_t at) {
    int32_t furthest = scrollbar_furthest(s);
    return at < 0 ? 0 : at > furthest ? furthest : at;
}

int32_t scrollbar_thumb_length(const struct scrollbar *s) {
    int64_t length = s->total > s->shown && s->total > 0 ? (int64_t)s->track * s->shown / s->total : s->track;
    length = length < SCROLLBAR_THUMB_MIN ? SCROLLBAR_THUMB_MIN : length;
    return length > s->track ? s->track : (int32_t)length;
}

int32_t scrollbar_thumb_at(const struct scrollbar *s) {
    int32_t furthest = scrollbar_furthest(s), free_track = s->track - scrollbar_thumb_length(s);
    return furthest > 0 ? (int32_t)((int64_t)free_track * scrollbar_clamp(s, s->at) / furthest) : 0;
}

int32_t scrollbar_scroll_for(const struct scrollbar *s, int32_t thumb_at) {
    int32_t furthest = scrollbar_furthest(s), free_track = s->track - scrollbar_thumb_length(s);
    if (free_track <= 0) {
        return 0;
    }
    thumb_at = thumb_at < 0 ? 0 : thumb_at > free_track ? free_track : thumb_at;
    return (int32_t)((int64_t)furthest * thumb_at / free_track);
}
