/* rio-video — a film player of RIO's own (Matt 2026-12-26): the test vehicle
 * for sound and for the hardware decoder, outside the browser. It opens a
 * file with the system's FFmpeg (demuxing, and decoding in software until the
 * video unit decodes), plays its sound through libpulse to soundd, shows its
 * pictures in a window of libui at the times the sound's clock says, and
 * **times every stage**: reading, decoding, converting, showing, and the
 * sound's own two. A line a second says how it goes; a table ends the run.
 *
 *   rio-video [-hw] [-seconds n] [-width w] [-threads n] [-noaudio] [-novideo] [-nodraw] <file>
 *
 * -hw gives the pictures to the video unit (/dev/video-decoder): FFmpeg only
 * takes the file apart, the unit decodes, and each frame goes from it to
 * the screen at the time the sound's clock says, through no processor.
 * -novideo plays the sound alone, -noaudio the pictures by the system's
 * clock, -nodraw decodes pictures without converting or showing them (what
 * the decoder alone can do). */
#define _GNU_SOURCE
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <errno.h>
#include <pthread.h>
#include <pulse/simple.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

#include "canvas.h"
#include "ui.h"
#include "video.h"

#define PACKETS 256u /* packets waiting for a decoder: some seconds of sound while the pictures are behind */
#define PICTURES 6u /* converted pictures waiting for their time */
#define SOUND_RATE 48000

/* /dev/video-decoder, as kernel/src/kernel/vpu_node.h has it. */
#define UNIT_PATH "/dev/video-decoder"
struct unit_frame {
    uint32_t index, width, height, stride, rate_num, rate_den, ended, reserved;
};
#define UNIT_NEXT 0x80205601u
#define UNIT_SHOW 0x40045602u
#define UNIT_DROP 0x40045603u
#define UNIT_END 0x00005604u

struct packets {
    pthread_mutex_t mu; /* protects everything below */
    pthread_cond_t changed;
    AVPacket *pkt[PACKETS];
    uint32_t head, count;
    bool ended; /* the file has no more for this queue */
};

struct picture {
    uint32_t *px;
    int64_t pts_ns;
};

enum { READ, VIDEO_DECODE, CONVERT, SHOW, AUDIO_DECODE, AUDIO_WRITE, STAGES };

static struct {
    /* options */
    const char *path;
    double seconds;
    int32_t width, threads;
    bool audio, video, draw, hw;
    /* the file and its decoders */
    AVFormatContext *file;
    AVCodecContext *vdec, *adec;
    int vstream, astream;
    struct SwsContext *sws;
    struct SwrContext *swr;
    pa_simple *sound;
    /* the video unit */
    int unit;
    AVBSFContext *annexb;      /* the file's H.264 as the unit takes it: start codes */
    struct video_times times;  /* of the pictures the unit holds; protected by mu */
    /* the window */
    struct ui ui;
    struct ui_window win;
    struct video_rect at;
    /* between the threads */
    struct packets vq, aq;
    pthread_mutex_t mu; /* protects pic, pic_head, pic_count and stage */
    pthread_cond_t pictures_changed;
    struct picture pic[PICTURES];
    uint32_t pic_head, pic_count;
    struct video_stage stage[STAGES];
    _Atomic bool stop, video_done;
    _Atomic bool first_picture; /* the unit has given one: the sound may start */
    _Atomic int64_t sound_clock_ns, sound_clock_at; /* the film's time by the sound, and when that was said */
    _Atomic uint64_t decoded, shown, dropped;
    int64_t started; /* the system clock when playing began: the film's clock until sound plays */
} p = {.width = 1152, .threads = 4, .audio = true, .video = true, .draw = true,
       .vq = {.mu = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER},
       .aq = {.mu = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER},
       .mu = PTHREAD_MUTEX_INITIALIZER, .pictures_changed = PTHREAD_COND_INITIALIZER,
       .stage = {{.name = "reading the file"}, {.name = "decoding a picture"}, {.name = "converting a picture"},
                 {.name = "showing a picture"}, {.name = "decoding sound"}, {.name = "writing sound"}}};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec;
}

static int64_t film_clock(void);

static void took(int stage, int64_t since) {
    pthread_mutex_lock(&p.mu);
    video_stage_add(&p.stage[stage], (uint64_t)(now_ns() - since));
    pthread_mutex_unlock(&p.mu);
}

/* ── packets between the reader and the decoders ───────────────────────── */

static void put_packet(struct packets *q, AVPacket *pkt) {
    pthread_mutex_lock(&q->mu);
    while (q->count == PACKETS && !atomic_load(&p.stop)) {
        pthread_cond_wait(&q->changed, &q->mu);
    }
    if (q->count < PACKETS) {
        q->pkt[(q->head + q->count++) % PACKETS] = pkt;
    } else {
        av_packet_free(&pkt);
    }
    pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->mu);
}

/* The next packet, or NULL when the file has ended (or the player stops). */
static AVPacket *take_packet(struct packets *q) {
    AVPacket *pkt = NULL;
    pthread_mutex_lock(&q->mu);
    while (q->count == 0 && !q->ended && !atomic_load(&p.stop)) {
        pthread_cond_wait(&q->changed, &q->mu);
    }
    if (q->count != 0) {
        pkt = q->pkt[q->head];
        q->head = (q->head + 1u) % PACKETS, q->count--;
    }
    pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->mu);
    return pkt;
}

static void end_packets(struct packets *q) {
    pthread_mutex_lock(&q->mu);
    q->ended = true;
    pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->mu);
}

/* A video packet to the unit: made into start-code form, written whole
 * (the unit's buffer fills when the film is ahead: wait for it), its time
 * kept for when the picture comes back out. */
static void give_to_the_unit(AVPacket *pkt) {
    int64_t pts = av_rescale_q(pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts, p.file->streams[p.vstream]->time_base,
                               (AVRational){1, 1000000000});
    if (av_bsf_send_packet(p.annexb, pkt) != 0) {
        return;
    }
    while (av_bsf_receive_packet(p.annexb, pkt) == 0) {
        for (int at = 0; at < pkt->size && !atomic_load(&p.stop);) {
            ssize_t n = write(p.unit, pkt->data + at, (size_t)(pkt->size - at));
            n > 0 ? (void)(at += (int)n) : (void)nanosleep(&(struct timespec){0, 2000000}, NULL);
        }
        av_packet_unref(pkt);
    }
    pthread_mutex_lock(&p.mu);
    (void)video_times_put(&p.times, pts);
    pthread_mutex_unlock(&p.mu);
}

/* The reader goes no further ahead of the film than two seconds (video.h). */
static void wait_for_the_clock(const AVPacket *pkt) {
    int64_t at = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts;
    int64_t ns = at == AV_NOPTS_VALUE ? 0
                                      : av_rescale_q(at, p.file->streams[pkt->stream_index]->time_base, (AVRational){1, 1000000000});
    while (!video_may_read_on(ns, film_clock()) && !atomic_load(&p.stop)) {
        nanosleep(&(struct timespec){0, 5000000}, NULL);
    }
}

/* The reader's thread: every packet to its decoder's queue, until the file
 * ends or the player stops. Ends both queues. */
static void *read_the_file(void *unused) {
    (void)unused;
    while (!atomic_load(&p.stop)) {
        AVPacket *pkt = av_packet_alloc();
        int64_t t = now_ns();
        if (pkt == NULL || av_read_frame(p.file, pkt) < 0) {
            av_packet_free(&pkt);
            break;
        }
        took(READ, t);
        wait_for_the_clock(pkt);
        if (pkt->stream_index == p.vstream && p.video && p.hw) {
            give_to_the_unit(pkt);
            av_packet_free(&pkt);
        } else if (pkt->stream_index == p.vstream && p.video) {
            put_packet(&p.vq, pkt);
        } else if (pkt->stream_index == p.astream && p.audio) {
            put_packet(&p.aq, pkt);
        } else {
            av_packet_free(&pkt);
        }
    }
    if (p.hw) {
        (void)ioctl(p.unit, UNIT_END);
    }
    end_packets(&p.vq), end_packets(&p.aq);
    return NULL;
}

/* ── pictures ──────────────────────────────────────────────────────────── */

/* The film's time now: by the sound once it plays, by the system's clock
 * from the start until then (and for a film played without sound). */
static int64_t film_clock(void) {
    int64_t at = atomic_load(&p.sound_clock_at);
    if (p.audio && at == 0 && p.hw) {
        return 0; /* the sound waits for the unit's first picture: the film has not begun */
    }
    return p.audio && at != 0 ? atomic_load(&p.sound_clock_ns) + (now_ns() - at) : now_ns() - p.started;
}

static int64_t pts_ns_of(const AVFrame *f, int stream) {
    AVRational tb = p.file->streams[stream]->time_base;
    int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : 0;
    return av_rescale_q(pts, tb, (AVRational){1, 1000000000});
}

/* A decoded picture converted to the window's pixels and queued for its
 * time; waits while the queue is full. */
static void queue_the_picture(const AVFrame *f) {
    struct picture *slot;
    int64_t t = now_ns();
    uint8_t *planes[4];
    int strides[4];
    pthread_mutex_lock(&p.mu);
    while (p.pic_count == PICTURES && !atomic_load(&p.stop)) {
        pthread_cond_wait(&p.pictures_changed, &p.mu);
    }
    slot = &p.pic[(p.pic_head + p.pic_count) % PICTURES];
    pthread_mutex_unlock(&p.mu);
    if (atomic_load(&p.stop)) {
        return;
    }
    t = now_ns();
    planes[0] = (uint8_t *)slot->px, strides[0] = p.at.w * 4;
    (void)sws_scale(p.sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, planes, strides);
    took(CONVERT, t);
    slot->pts_ns = pts_ns_of(f, p.vstream);
    pthread_mutex_lock(&p.mu);
    p.pic_count++;
    pthread_mutex_unlock(&p.mu);
}

/* A picture already too late is not converted (that costs more than the
 * decoding did), and the decoder is told what to leave out from here on. */
static void keep_up_with_the_sound(const AVFrame *f) {
    static const enum AVDiscard leave_out[] = {AVDISCARD_DEFAULT, AVDISCARD_NONREF, AVDISCARD_NONKEY};
    int64_t behind = film_clock() - pts_ns_of(f, p.vstream);
    p.vdec->skip_frame = leave_out[video_skip(behind)];
    if (behind > VIDEO_LATE_NS) {
        atomic_fetch_add(&p.dropped, 1);
        return;
    }
    queue_the_picture(f);
}

/* One packet through the decoder; every picture that comes out is counted,
 * and converted and queued unless only the decoder is being measured. */
static void decode_pictures(AVPacket *pkt, AVFrame *f) {
    int64_t t = now_ns();
    bool sent = avcodec_send_packet(p.vdec, pkt) == 0;
    while (sent && avcodec_receive_frame(p.vdec, f) == 0) {
        took(VIDEO_DECODE, t);
        atomic_fetch_add(&p.decoded, 1);
        if (p.draw) {
            keep_up_with_the_sound(f);
        }
        av_frame_unref(f);
        t = now_ns();
    }
}

static void *decode_video(void *unused) {
    AVFrame *f = av_frame_alloc();
    AVPacket *pkt;
    (void)unused;
    while ((pkt = take_packet(&p.vq)) != NULL) {
        decode_pictures(pkt, f);
        av_packet_free(&pkt);
    }
    decode_pictures(NULL, f); /* what the decoder still holds */
    av_frame_free(&f);
    atomic_store(&p.video_done, true);
    return NULL;
}

/* A frame out of the unit: at its time on the screen, or given back unseen
 * when its time has long passed and the next is as good as there. */
static void show_the_units_frame(const struct unit_frame *f) {
    int64_t pts = 0, t;
    pthread_mutex_lock(&p.mu);
    (void)video_times_take(&p.times, &pts);
    pthread_mutex_unlock(&p.mu);
    while (video_due(pts, film_clock(), true) == VIDEO_WAIT && !atomic_load(&p.stop)) {
        nanosleep(&(struct timespec){0, 1000000}, NULL);
    }
    t = now_ns();
    if (video_due(pts, film_clock(), true) == VIDEO_DROP) {
        (void)ioctl(p.unit, UNIT_DROP, &f->index);
        atomic_fetch_add(&p.dropped, 1);
        return;
    }
    (void)ioctl(p.unit, UNIT_SHOW, &f->index);
    took(SHOW, t);
    atomic_fetch_add(&p.shown, 1);
}

/* The unit's thread: a frame asked for, shown, and again, until the stream
 * is over. "Again" means the unit waits for more of the stream. */
static void *decode_in_the_unit(void *unused) {
    (void)unused;
    while (!atomic_load(&p.stop)) {
        struct unit_frame f = {0};
        int64_t t = now_ns();
        if (ioctl(p.unit, UNIT_NEXT, &f) != 0) {
            nanosleep(&(struct timespec){0, 2000000}, NULL);
            continue;
        }
        if (f.ended != 0) {
            break;
        }
        took(VIDEO_DECODE, t);
        atomic_fetch_add(&p.decoded, 1);
        atomic_store(&p.first_picture, true);
        show_the_units_frame(&f);
    }
    atomic_store(&p.video_done, true);
    return NULL;
}

/* ── sound ─────────────────────────────────────────────────────────────── */

/* One decoded frame of sound as 16-bit stereo to soundd; the film's clock is
 * what has been written less what soundd still holds. */
static void play_sound(const AVFrame *f, int64_t *written) {
    static int16_t out[2 * 16384];
    uint8_t *to = (uint8_t *)out;
    int err = 0, n = swr_convert(p.swr, &to, 16384, (const uint8_t **)f->extended_data, f->nb_samples);
    int64_t t = now_ns();
    if (n <= 0 || pa_simple_write(p.sound, out, (size_t)n * 4u, &err) < 0) {
        return;
    }
    took(AUDIO_WRITE, t);
    *written += n;
    atomic_store(&p.sound_clock_ns, *written * 1000000000ll / SOUND_RATE - (int64_t)pa_simple_get_latency(p.sound, &err) * 1000);
    atomic_store(&p.sound_clock_at, now_ns());
}

/* With the unit decoding, the sound starts when its first picture is there
 * (its frame memory takes seconds to make): five seconds at most. */
static void wait_for_the_first_picture(void) {
    int64_t until = now_ns() + 5000000000ll;
    while (p.hw && p.video && !atomic_load(&p.first_picture) && !atomic_load(&p.stop) && now_ns() < until) {
        nanosleep(&(struct timespec){0, 5000000}, NULL);
    }
}

static void *decode_audio(void *unused) {
    AVFrame *f = av_frame_alloc();
    AVPacket *pkt;
    int64_t written = 0;
    (void)unused;
    wait_for_the_first_picture();
    while ((pkt = take_packet(&p.aq)) != NULL) {
        int64_t t = now_ns();
        bool sent = avcodec_send_packet(p.adec, pkt) == 0;
        while (sent && avcodec_receive_frame(p.adec, f) == 0) {
            took(AUDIO_DECODE, t);
            play_sound(f, &written);
            av_frame_unref(f);
            t = now_ns();
        }
        av_packet_free(&pkt);
    }
    av_frame_free(&f);
    return NULL;
}

/* ── opening ───────────────────────────────────────────────────────────── */

static AVCodecContext *a_decoder(int stream, int threads) {
    const AVCodecParameters *par = p.file->streams[stream]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    AVCodecContext *c = codec != NULL ? avcodec_alloc_context3(codec) : NULL;
    if (c == NULL || avcodec_parameters_to_context(c, par) < 0) {
        return NULL;
    }
    c->thread_count = threads;
    return avcodec_open2(c, codec, NULL) == 0 ? c : NULL;
}

static bool open_the_sound(void) {
    static const pa_sample_spec spec = {.format = PA_SAMPLE_S16LE, .rate = SOUND_RATE, .channels = 2};
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    int err = 0;
    p.adec = a_decoder(p.astream, 1);
    if (p.adec == NULL ||
        swr_alloc_set_opts2(&p.swr, &stereo, AV_SAMPLE_FMT_S16, SOUND_RATE, &p.adec->ch_layout, p.adec->sample_fmt,
                            p.adec->sample_rate, 0, NULL) < 0 ||
        swr_init(p.swr) < 0) {
        fprintf(stderr, "rio-video: no decoder for its sound (%s)\n",
                avcodec_get_name(p.file->streams[p.astream]->codecpar->codec_id));
        return false;
    }
    p.sound = pa_simple_new(NULL, "rio-video", PA_STREAM_PLAYBACK, NULL, "film", &spec, NULL, NULL, &err);
    if (p.sound == NULL) {
        fprintf(stderr, "rio-video: the sound server did not take a stream (%d)\n", err);
    }
    return p.sound != NULL;
}

/* The video unit, and the filter that gives it the file's H.264 with start codes. */
static bool open_the_unit(void) {
    const AVBitStreamFilter *filter = av_bsf_get_by_name("h264_mp4toannexb");
    p.unit = open(UNIT_PATH, O_RDWR);
    if (p.unit < 0 || filter == NULL || av_bsf_alloc(filter, &p.annexb) != 0) {
        fprintf(stderr, "rio-video: %s: %s\n", UNIT_PATH, p.unit < 0 ? strerror(errno) : "no filter for its stream");
        return false;
    }
    avcodec_parameters_copy(p.annexb->par_in, p.file->streams[p.vstream]->codecpar);
    p.annexb->time_base_in = p.file->streams[p.vstream]->time_base;
    p.draw = false; /* the unit's frames go to the screen by themselves */
    return av_bsf_init(p.annexb) == 0;
}

/* The pictures' decoder, the window and the converter to its size. */
static bool open_the_pictures(void) {
    if (p.hw) {
        return open_the_unit();
    }
    p.vdec = a_decoder(p.vstream, p.threads);
    if (p.vdec == NULL) {
        return false;
    }
    p.at = video_fit(p.vdec->width, p.vdec->height, p.width, p.width);
    if (!p.draw) {
        return true;
    }
    if (ui_connect(&p.ui) != 0 || ui_window_open(&p.ui, &p.win, p.at.w, p.at.h + UI_CONTENT_TOP, "Video") != 0) {
        fprintf(stderr, "rio-video: no window: %s\n", strerror(errno));
        return false;
    }
    p.sws = sws_getContext(p.vdec->width, p.vdec->height, p.vdec->pix_fmt, p.at.w, p.at.h, AV_PIX_FMT_BGRA,
                           SWS_FAST_BILINEAR, NULL, NULL, NULL);
    for (uint32_t i = 0; i < PICTURES; i++) {
        p.pic[i].px = malloc((size_t)p.at.w * (size_t)p.at.h * 4u);
    }
    return p.sws != NULL && p.pic[PICTURES - 1u].px != NULL;
}

static bool open_the_file(void) {
    if (avformat_open_input(&p.file, p.path, NULL, NULL) < 0 || avformat_find_stream_info(p.file, NULL) < 0) {
        fprintf(stderr, "rio-video: %s cannot be opened as a film\n", p.path);
        return false;
    }
    p.vstream = av_find_best_stream(p.file, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    p.astream = av_find_best_stream(p.file, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    p.video = p.video && p.vstream >= 0, p.audio = p.audio && p.astream >= 0;
    if (p.video && !open_the_pictures()) {
        fprintf(stderr, "rio-video: no decoder or no window for its pictures\n");
        return false;
    }
    if (p.audio && !open_the_sound()) {
        p.audio = false;
    }
    return p.video || p.audio;
}

/* ── showing ───────────────────────────────────────────────────────────── */

static void show(const struct picture *pic) {
    int64_t t = now_ns();
    for (int32_t y = 0; y < p.at.h; y++) {
        memcpy(p.win.canvas.px + (size_t)(y + UI_CONTENT_TOP) * (size_t)p.win.canvas.stride, pic->px + (size_t)y * (size_t)p.at.w,
               (size_t)p.at.w * 4u);
    }
    ui_damage(&p.ui, &p.win, (struct canvas_rect){0, UI_CONTENT_TOP, p.at.w, p.at.h});
    took(SHOW, t);
    atomic_fetch_add(&p.shown, 1);
}

/* Every queued picture whose time has come: shown, or thrown away when it is
 * late and another waits. True while pictures may still come. */
static bool show_what_is_due(void) {
    for (;;) {
        struct picture pic;
        enum video_due due;
        pthread_mutex_lock(&p.mu);
        if (p.pic_count == 0) {
            pthread_mutex_unlock(&p.mu);
            return !atomic_load(&p.video_done);
        }
        pic = p.pic[p.pic_head];
        due = video_due(pic.pts_ns, film_clock(), p.pic_count > 1);
        if (due != VIDEO_WAIT) {
            p.pic_head = (p.pic_head + 1u) % PICTURES, p.pic_count--;
            pthread_cond_broadcast(&p.pictures_changed);
        }
        pthread_mutex_unlock(&p.mu);
        if (due == VIDEO_WAIT) {
            return true;
        }
        due == VIDEO_SHOW ? show(&pic) : (void)atomic_fetch_add(&p.dropped, 1);
    }
}

static void say_how_it_goes(uint64_t *before) {
    int64_t started = p.started;
    uint64_t decoded = atomic_load(&p.decoded), shown = atomic_load(&p.shown), dropped = atomic_load(&p.dropped);
    printf("rio-video: %5.1f s, film at %6.2f s: decoded %3llu, shown %3llu, dropped %3llu this second\n",
           (double)(now_ns() - started) / 1e9, (double)film_clock() / 1e9, (unsigned long long)(decoded - before[0]),
           (unsigned long long)(shown - before[1]), (unsigned long long)(dropped - before[2]));
    fflush(stdout);
    before[0] = decoded, before[1] = shown, before[2] = dropped;
}

/* The player's own thread: the window's events, pictures at their times, a
 * line a second; until the film ends, the time asked for is up, or the
 * window is closed. */
static void play(void) {
    int64_t started = p.started, said = started;
    uint64_t before[3] = {0, 0, 0};
    bool more = true;
    while (more && !atomic_load(&p.stop)) {
        struct window_event ev;
        if (p.draw && p.video) {
            if (ui_next_event(&p.ui, &ev, 2) == 1 && ev.kind == EV_CLOSE) {
                break;
            }
            more = show_what_is_due();
        } else {
            nanosleep(&(struct timespec){0, 2000000}, NULL);
            more = p.video ? !atomic_load(&p.video_done) : true;
        }
        if (now_ns() - said >= 1000000000ll) {
            say_how_it_goes(before), said += 1000000000ll;
        }
        more = more && (p.seconds <= 0 || (double)(now_ns() - started) / 1e9 < p.seconds);
    }
    atomic_store(&p.stop, true);
    printf("rio-video: played for %.1f s; %llu pictures decoded, %llu shown, %llu dropped\n", (double)(now_ns() - started) / 1e9,
           (unsigned long long)atomic_load(&p.decoded), (unsigned long long)atomic_load(&p.shown),
           (unsigned long long)atomic_load(&p.dropped));
}

static void wake_everyone(void) {
    pthread_mutex_lock(&p.mu), pthread_cond_broadcast(&p.pictures_changed), pthread_mutex_unlock(&p.mu);
    pthread_mutex_lock(&p.vq.mu), pthread_cond_broadcast(&p.vq.changed), pthread_mutex_unlock(&p.vq.mu);
    pthread_mutex_lock(&p.aq.mu), pthread_cond_broadcast(&p.aq.changed), pthread_mutex_unlock(&p.aq.mu);
}

static bool options(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-seconds") == 0 && i + 1 < argc) {
            p.seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "-width") == 0 && i + 1 < argc) {
            p.width = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-threads") == 0 && i + 1 < argc) {
            p.threads = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-hw") == 0) {
            p.hw = true;
        } else if (strcmp(argv[i], "-noaudio") == 0) {
            p.audio = false;
        } else if (strcmp(argv[i], "-novideo") == 0) {
            p.video = false;
        } else if (strcmp(argv[i], "-nodraw") == 0) {
            p.draw = false;
        } else {
            p.path = argv[i];
        }
    }
    return p.path != NULL && p.width >= 64 && p.threads >= 1;
}

int main(int argc, char **argv) {
    pthread_t reader, pictures, sound;
    char line[160];
    if (!options(argc, argv)) {
        fprintf(stderr, "usage: rio-video [-hw] [-seconds n] [-width w] [-threads n] [-noaudio] [-novideo] [-nodraw] <file>\n");
        return 2;
    }
    if (!open_the_file()) {
        return 1;
    }
    if (p.video && !p.hw) {
        printf("rio-video: %dx%d %s, shown at %dx%d, %d decoder threads\n", p.vdec->width, p.vdec->height,
               avcodec_get_name(p.vdec->codec_id), p.at.w, p.at.h, p.threads);
    }
    p.started = now_ns();
    pthread_create(&reader, NULL, read_the_file, NULL);
    p.video ? pthread_create(&pictures, NULL, p.hw ? decode_in_the_unit : decode_video, NULL) : 0;
    p.audio ? pthread_create(&sound, NULL, decode_audio, NULL) : 0;
    play();
    wake_everyone();
    pthread_join(reader, NULL);
    p.video ? pthread_join(pictures, NULL) : 0;
    p.audio ? pthread_join(sound, NULL) : 0;
    if (p.video && p.draw) {
        ui_window_close(&p.ui, &p.win), ui_disconnect(&p.ui);
    }
    if (p.hw) {
        close(p.unit); /* the picture leaves the screen */
    }
    for (int i = 0; i < STAGES; i++) {
        video_stage_line(&p.stage[i], line, sizeof line);
        printf("rio-video: %s\n", line);
    }
    return 0;
}
