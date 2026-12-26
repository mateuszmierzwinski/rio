/* video — what the player decides without touching a file, a decoder or the
 * screen: when a decoded picture is due against the clock, where a film of
 * one shape goes in a window of another, and the sums of how long each stage
 * of playing took. Pure, tested on the host; rio-video's main does the rest. */
#ifndef RIO_VIDEO_H
#define RIO_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

/* What to do with the next decoded picture, given the clock. */
enum video_due { VIDEO_WAIT, VIDEO_SHOW, VIDEO_DROP };

#define VIDEO_EARLY_NS 2000000ll  /* shown up to 2 ms before its time: the screen's own frame is longer */
#define VIDEO_LATE_NS 50000000ll  /* later than 50 ms it is thrown away, if another waits behind it */

/* `pts_ns` is the picture's time, `clock_ns` the film's time now, `more`
 * whether a later picture is already decoded. A late picture is still shown
 * when nothing waits behind it: a slow decoder shows what it has. */
enum video_due video_due(int64_t pts_ns, int64_t clock_ns, bool more);

/* How much the pictures' decoder leaves out when it cannot keep up with the
 * sound: nothing, the pictures no other picture is built from, or all but
 * the ones that stand alone. */
enum video_skip { VIDEO_SKIP_NONE, VIDEO_SKIP_UNUSED, VIDEO_SKIP_TO_WHOLE };

#define VIDEO_BEHIND_NS 150000000ll     /* 150 ms behind the sound: leave out what nothing is built from */
#define VIDEO_FAR_BEHIND_NS 1500000000ll /* 1.5 s: only whole pictures until it has caught up */

/* By how far the last decoded picture was behind the clock. */
enum video_skip video_skip(int64_t behind_ns);

#define VIDEO_AHEAD_NS 2000000000ll /* the file is read this far ahead of the film's clock, and no further */

/* Whether a packet with this time may be read on now. Reading by time and
 * not by room keeps pictures and sound level: a reader that fills one
 * decoder's buffer and then waits for it starves the other, and when the
 * other is the sound, the clock the first waits for. */
bool video_may_read_on(int64_t packet_ns, int64_t clock_ns);

/* The times of the pictures given to a decoder that hands them back in the
 * order they are shown: the next one out is the earliest time still in. */
#define VIDEO_TIMES 128u
struct video_times {
    int64_t pts_ns[VIDEO_TIMES];
    uint32_t n;
};

/* False when it is full (the time is lost: the picture is shown by the one before it). */
bool video_times_put(struct video_times *t, int64_t pts_ns);
/* The earliest, taken out; false when there is none. */
bool video_times_take(struct video_times *t, int64_t *pts_ns);

struct video_rect {
    int32_t x, y, w, h;
};

/* The largest rectangle of the film's shape (film_w : film_h) inside a
 * window's room, centred, its sides even. Empty for a size that is none. */
struct video_rect video_fit(int32_t film_w, int32_t film_h, int32_t room_w, int32_t room_h);

/* How long a stage took, summed: how often, in all, and at worst. */
struct video_stage {
    const char *name;
    uint64_t n, total_ns, worst_ns;
};

void video_stage_add(struct video_stage *s, uint64_t took_ns);
/* The average in milliseconds (0 with nothing added). */
double video_stage_average_ms(const struct video_stage *s);
/* "name: n times, avg 1.23 ms, worst 4.56 ms, 7.8 s in all" into out. */
void video_stage_line(const struct video_stage *s, char *out, uint32_t room);

#endif
