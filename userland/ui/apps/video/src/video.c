#include "video.h"

#include <stdio.h>

enum video_due video_due(int64_t pts_ns, int64_t clock_ns, bool more) {
    if (pts_ns - clock_ns > VIDEO_EARLY_NS) {
        return VIDEO_WAIT;
    }
    return more && clock_ns - pts_ns > VIDEO_LATE_NS ? VIDEO_DROP : VIDEO_SHOW;
}

enum video_skip video_skip(int64_t behind_ns) {
    if (behind_ns > VIDEO_FAR_BEHIND_NS) {
        return VIDEO_SKIP_TO_WHOLE;
    }
    return behind_ns > VIDEO_BEHIND_NS ? VIDEO_SKIP_UNUSED : VIDEO_SKIP_NONE;
}

bool video_may_read_on(int64_t packet_ns, int64_t clock_ns) {
    return packet_ns - clock_ns <= VIDEO_AHEAD_NS;
}

bool video_times_put(struct video_times *t, int64_t pts_ns) {
    uint32_t at = t->n;
    if (t->n == VIDEO_TIMES) {
        return false;
    }
    while (at > 0 && t->pts_ns[at - 1u] < pts_ns) { /* kept latest first: the earliest is the last */
        t->pts_ns[at] = t->pts_ns[at - 1u];
        at--;
    }
    t->pts_ns[at] = pts_ns;
    t->n++;
    return true;
}

bool video_times_take(struct video_times *t, int64_t *pts_ns) {
    if (t->n == 0) {
        return false;
    }
    *pts_ns = t->pts_ns[--t->n];
    return true;
}

struct video_rect video_fit(int32_t film_w, int32_t film_h, int32_t room_w, int32_t room_h) {
    struct video_rect r = {0, 0, 0, 0};
    if (film_w <= 0 || film_h <= 0 || room_w <= 1 || room_h <= 1) {
        return r;
    }
    r.w = room_w, r.h = (int32_t)((int64_t)room_w * film_h / film_w);
    if (r.h > room_h) {
        r.h = room_h, r.w = (int32_t)((int64_t)room_h * film_w / film_h);
    }
    r.w &= ~1, r.h &= ~1;
    r.x = (room_w - r.w) / 2, r.y = (room_h - r.h) / 2;
    return r;
}

void video_stage_add(struct video_stage *s, uint64_t took_ns) {
    s->n++, s->total_ns += took_ns;
    s->worst_ns = took_ns > s->worst_ns ? took_ns : s->worst_ns;
}

double video_stage_average_ms(const struct video_stage *s) {
    return s->n != 0 ? (double)s->total_ns / (double)s->n / 1e6 : 0.0;
}

void video_stage_line(const struct video_stage *s, char *out, uint32_t room) {
    snprintf(out, room, "%-22s %7llu times, avg %8.2f ms, worst %8.2f ms, %7.2f s in all", s->name,
             (unsigned long long)s->n, video_stage_average_ms(s), (double)s->worst_ns / 1e6, (double)s->total_ns / 1e9);
}
