#define _GNU_SOURCE
#include "player.h"

#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "heard.h"
#include "media.h"
#include "playlist.h"
#include "stream_client.h"
#include "wave.h"

#define LOOK_NS 5000000L        /* 5 ms between looks while the server's ring is as full as wanted */
#define SERVER_GONE_LOOKS 200u  /* a second without the sound server: the track ends as failed */
#define FLUSH_LOOKS 10u         /* 50 ms for the server to drop what was queued before a seek */
#define FALLBACK_RATE 48000u    /* for a file at a rate the server's streams do not take */
#define NO_SEEK (-1)

_Static_assert(PLAYER_BANDS == WAVE_BANDS, "the spectrum's bars are wave.h's");

static struct {
    /* the window's thread's own */
    pthread_t thread;
    bool running; /* a track's thread was started and not yet waited for */
    char path[PLAYLIST_PATH];
    /* between the threads */
    _Atomic bool stop, paused, ended, failed;
    _Atomic int64_t seek_ms, position_ms, duration_ms;
    _Atomic uint32_t volume, queued;
    pthread_mutex_t mu; /* protects eq, heard, rate, title and problem */
    struct equaliser eq;
    struct heard heard;
    uint32_t rate;
    char title[LABEL_TITLE], problem[PLAYER_PROBLEM];
    /* the track's thread's own */
    AVFormatContext *file;
    AVCodecContext *decoder;
    struct SwrContext *shaper; /* to 16-bit stereo */
    int stream;
    struct stream_client out;
    bool out_open, out_paused;
    int16_t *shaped;       /* a decoded frame as 16-bit stereo */
    int shaped_room;       /* frames it holds */
    int64_t since_ms;      /* the track's time at the first frame sent since the start or a seek */
    int64_t sent;          /* frames sent since then */
    bool since_known;
} p = {.mu = PTHREAD_MUTEX_INITIALIZER};

/* ── what the window is told ───────────────────────────────────────────── */

static void say_the_problem(const char *problem) {
    pthread_mutex_lock(&p.mu);
    snprintf(p.problem, sizeof p.problem, "%s", problem);
    pthread_mutex_unlock(&p.mu);
}

/* The moment heard: what was sent less what the server still holds. */
static void say_where_it_is(void) {
    uint32_t queued = stream_queued(&p.out);
    int64_t heard_frames = p.sent > (int64_t)queued ? p.sent - (int64_t)queued : 0;
    atomic_store(&p.queued, queued);
    if (p.since_known) {
        atomic_store(&p.position_ms, p.since_ms + heard_frames * 1000 / (int64_t)p.out.slot->rate);
    }
}

static void look_again_soon(void) {
    nanosleep(&(struct timespec){0, LOOK_NS}, NULL);
}

/* ── the stream ────────────────────────────────────────────────────────── */

/* The volume and the pause as the window last set them, given to the server. */
static void follow_the_window(void) {
    bool paused = atomic_load(&p.paused);
    p.out.slot->gain = streams_level(streams_level_word(atomic_load(&p.volume)));
    if (paused != p.out_paused) {
        stream_pause(&p.out, paused ? 1 : 0);
        p.out_paused = paused;
    }
}

/* As many of the frames as keep the server's ring at its cushion; how many. */
static uint32_t send_some(const int16_t *frames, uint32_t n) {
    uint32_t queued = stream_queued(&p.out), room = queued < PLAYER_CUSHION ? PLAYER_CUSHION - queued : 0;
    uint32_t done = atomic_load(&p.paused) ? 0 : stream_write_some(&p.out, frames, n < room ? n : room);
    p.sent += done;
    return done;
}

/* Whether the sound server has been gone for a second (counted in `looks`). */
static bool the_server_is_gone(uint32_t *looks) {
    *looks = atomic_load(&p.out.area->server) == 0 ? *looks + 1u : 0;
    if (*looks > SERVER_GONE_LOOKS) {
        say_the_problem("The sound server stopped.");
        atomic_store(&p.failed, true);
        atomic_store(&p.stop, true);
    }
    return *looks > SERVER_GONE_LOOKS;
}

/* Every frame to the server, waiting for room; given up when the player
 * stops or a seek is asked for (what is left would be dropped anyway). */
static void send(const int16_t *frames, uint32_t n) {
    uint32_t gone_looks = 0;
    while (n > 0 && !atomic_load(&p.stop) && atomic_load(&p.seek_ms) == NO_SEEK && !the_server_is_gone(&gone_looks)) {
        uint32_t done;
        follow_the_window();
        done = send_some(frames, n);
        frames += (size_t)done * 2u, n -= done;
        say_where_it_is();
        if (done == 0) {
            look_again_soon();
        }
    }
}

/* A chunk through the equaliser, remembered for the spectrum, and sent. */
static void play_a_chunk(int16_t *frames, uint32_t n) {
    pthread_mutex_lock(&p.mu);
    equaliser_process(&p.eq, frames, n);
    heard_put(&p.heard, frames, n);
    pthread_mutex_unlock(&p.mu);
    send(frames, n);
}

/* ── decoding ──────────────────────────────────────────────────────────── */

/* Room for a decoded frame of `frames` frames as 16-bit stereo. */
static bool room_to_shape(int frames) {
    int16_t *grown;
    if (frames <= p.shaped_room) {
        return true;
    }
    grown = realloc(p.shaped, (size_t)frames * 2u * sizeof(int16_t));
    if (grown == NULL) {
        return false;
    }
    p.shaped = grown, p.shaped_room = frames;
    return true;
}

/* The track's time at this frame, taken once after the start and after each seek. */
static void note_the_time(const AVFrame *f) {
    AVRational base = p.file->streams[p.stream]->time_base;
    int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    if (p.since_known) {
        return;
    }
    p.since_ms = pts != AV_NOPTS_VALUE ? av_rescale_q(pts, base, (AVRational){1, 1000}) : atomic_load(&p.position_ms);
    p.since_ms = p.since_ms < 0 ? 0 : p.since_ms;
    p.sent = 0, p.since_known = true;
}

/* One decoded frame shaped to 16-bit stereo and played chunk by chunk. */
static void play_a_frame(const AVFrame *f) {
    int wanted = swr_get_out_samples(p.shaper, f->nb_samples), n;
    uint8_t *to;
    if (wanted <= 0 || !room_to_shape(wanted)) {
        return;
    }
    to = (uint8_t *)p.shaped;
    n = swr_convert(p.shaper, &to, wanted, (const uint8_t **)f->extended_data, f->nb_samples);
    note_the_time(f);
    for (int at = 0; at < n; at += (int)PLAYER_CHUNK) {
        play_a_chunk(p.shaped + (size_t)at * 2u, (uint32_t)(n - at < (int)PLAYER_CHUNK ? n - at : (int)PLAYER_CHUNK));
    }
}

/* Every frame the decoder has ready, played. */
static void play_what_is_decoded(AVFrame *f) {
    while (!atomic_load(&p.stop) && atomic_load(&p.seek_ms) == NO_SEEK && avcodec_receive_frame(p.decoder, f) == 0) {
        play_a_frame(f);
        av_frame_unref(f);
    }
}

/* What the server holds is dropped, and it is given a moment to do so:
 * frames written before it has would be dropped with the rest. */
static void drop_what_is_queued(void) {
    stream_flush(&p.out);
    for (uint32_t looks = 0; looks < FLUSH_LOOKS && stream_queued(&p.out) != 0; looks++) {
        look_again_soon();
    }
}

/* A seek the window asked for: the file and the decoder moved there, what
 * was on its way dropped, the equaliser's memory cleared. */
static void take_a_seek(void) {
    int64_t to = atomic_exchange(&p.seek_ms, NO_SEEK);
    if (to == NO_SEEK) {
        return;
    }
    if (av_seek_frame(p.file, -1, to * (AV_TIME_BASE / 1000), AVSEEK_FLAG_BACKWARD) < 0) {
        return; /* a file that cannot be moved in plays on */
    }
    avcodec_flush_buffers(p.decoder);
    drop_what_is_queued();
    pthread_mutex_lock(&p.mu);
    equaliser_reset(&p.eq);
    heard_reset(&p.heard);
    pthread_mutex_unlock(&p.mu);
    p.since_known = false;
    atomic_store(&p.position_ms, to);
}

/* The next packet of the file decoded and played; false at the file's end,
 * after what the decoder still held was played too. */
static bool play_some(AVPacket *packet, AVFrame *f) {
    bool more;
    take_a_seek();
    more = av_read_frame(p.file, packet) >= 0;
    if (!more) {
        (void)avcodec_send_packet(p.decoder, NULL);
    } else if (packet->stream_index == p.stream) {
        (void)avcodec_send_packet(p.decoder, packet);
    }
    play_what_is_decoded(f);
    av_packet_unref(packet);
    return more;
}

/* The file is through: waits until the server has played what it holds.
 * False when the window asked for a seek meanwhile (the track goes on). */
static bool play_out(void) {
    uint32_t gone_looks = 0;
    while (!atomic_load(&p.stop) && atomic_load(&p.seek_ms) == NO_SEEK && stream_queued(&p.out) != 0 &&
           !the_server_is_gone(&gone_looks)) {
        follow_the_window();
        say_where_it_is();
        look_again_soon();
    }
    return atomic_load(&p.seek_ms) == NO_SEEK;
}

/* ── opening and closing a track ───────────────────────────────────────── */

/* The decoder for the file's sound. */
static bool open_the_decoder(void) {
    const AVCodecParameters *par = p.file->streams[p.stream]->codecpar;
    const AVCodec *codec = avcodec_find_decoder(par->codec_id);
    p.decoder = codec != NULL ? avcodec_alloc_context3(codec) : NULL;
    return p.decoder != NULL && avcodec_parameters_to_context(p.decoder, par) >= 0 && avcodec_open2(p.decoder, codec, NULL) == 0 &&
           p.decoder->sample_rate > 0;
}

/* The rate the stream is opened at: the file's own when the server's streams take it (they resample). */
static uint32_t stream_rate(void) {
    uint32_t rate = (uint32_t)p.decoder->sample_rate;
    return rate >= 8000u && rate <= 192000u ? rate : FALLBACK_RATE;
}

/* The shaper from the decoder's samples to 16-bit stereo at the stream's rate. */
static bool open_the_shaper(uint32_t rate) {
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    return swr_alloc_set_opts2(&p.shaper, &stereo, AV_SAMPLE_FMT_S16, (int)rate, &p.decoder->ch_layout, p.decoder->sample_fmt,
                               p.decoder->sample_rate, 0, NULL) >= 0 &&
           swr_init(p.shaper) >= 0;
}

/* Why the sound server gave no stream, in words. */
static const char *why_no_stream(int error) {
    switch (error) {
    case ENOENT: return "The sound server is not running.";
    case EACCES: return "Music is not let into the sound server's area.";
    case EBUSY: return "Every stream of the sound server is taken.";
    default: return "The sound server gave no stream.";
    }
}

/* A stream of the sound server at `rate`, and the equaliser set for it. */
static bool open_the_stream(uint32_t rate) {
    if (stream_open(&p.out, STREAMS_DEVICE, rate, 2, 0.0f) != 0) {
        say_the_problem(why_no_stream(errno));
        return false;
    }
    p.out_open = true, p.out_paused = false;
    follow_the_window();
    pthread_mutex_lock(&p.mu);
    equaliser_set_rate(&p.eq, rate);
    heard_reset(&p.heard);
    p.rate = rate;
    pthread_mutex_unlock(&p.mu);
    return true;
}

/* The file, its name and length for the window, its decoder and the shaper. */
static bool open_the_file(void) {
    char title[LABEL_TITLE];
    p.file = media_open(p.path);
    p.stream = p.file != NULL ? media_sound_stream(p.file) : -1;
    if (p.stream < 0) {
        say_the_problem("Not a file of music that can be played.");
        return false;
    }
    media_title(p.file, p.stream, p.path, title, sizeof title);
    pthread_mutex_lock(&p.mu);
    memcpy(p.title, title, sizeof title);
    pthread_mutex_unlock(&p.mu);
    atomic_store(&p.duration_ms, media_duration_ms(p.file));
    if (!open_the_decoder() || !open_the_shaper(stream_rate())) {
        say_the_problem("FFmpeg has no decoder for its sound.");
        return false;
    }
    return true;
}

/* Everything a track had open, let go. A track that was stopped is cut:
 * what the server still held is dropped. */
static void close_the_track(void) {
    if (p.out_open) {
        if (atomic_load(&p.stop)) {
            stream_flush(&p.out);
        }
        stream_close(&p.out);
    }
    swr_free(&p.shaper);
    avcodec_free_context(&p.decoder);
    if (p.file != NULL) {
        avformat_close_input(&p.file);
    }
    free(p.shaped);
    p.shaped = NULL, p.shaped_room = 0, p.out_open = false, p.since_known = false;
    atomic_store(&p.queued, 0);
}

/* The file played from where it is to its end; true when it got there by itself. */
static bool play_to_the_end(void) {
    AVPacket *packet = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    bool through = false;
    while (packet != NULL && f != NULL && !through && !atomic_load(&p.stop)) {
        through = !play_some(packet, f) && play_out();
    }
    av_packet_free(&packet);
    av_frame_free(&f);
    return through && !atomic_load(&p.stop);
}

/* A track's thread: started by player_play, it opens the file and the
 * stream, plays until the end or until player_stop sets `stop`, closes what
 * it opened and ends; player_stop (or the next player_play) waits for it. */
static void *play_the_track(void *unused) {
    (void)unused;
    if (!open_the_file() || !open_the_stream(stream_rate())) {
        atomic_store(&p.failed, true);
    } else if (play_to_the_end()) {
        atomic_store(&p.ended, true);
    }
    close_the_track();
    return NULL;
}

/* ── the window's side ─────────────────────────────────────────────────── */

void player_init(const struct equaliser_settings *set, uint32_t volume_percent) {
    equaliser_init(&p.eq, FALLBACK_RATE);
    equaliser_apply(&p.eq, set);
    atomic_store(&p.volume, volume_percent);
    atomic_store(&p.seek_ms, NO_SEEK);
    atomic_store(&p.duration_ms, -1);
}

void player_stop(void) {
    if (p.running) {
        atomic_store(&p.stop, true);
        pthread_join(p.thread, NULL);
        p.running = false;
    }
    atomic_store(&p.ended, false), atomic_store(&p.failed, false);
    atomic_store(&p.position_ms, 0);
}

void player_play(const char *path) {
    player_stop();
    snprintf(p.path, sizeof p.path, "%s", path);
    label_title(NULL, NULL, path, p.title, sizeof p.title);
    p.problem[0] = '\0';
    atomic_store(&p.stop, false), atomic_store(&p.paused, false), atomic_store(&p.failed, false);
    atomic_store(&p.seek_ms, NO_SEEK), atomic_store(&p.duration_ms, -1);
    p.running = pthread_create(&p.thread, NULL, play_the_track, NULL) == 0;
    if (!p.running) {
        snprintf(p.problem, sizeof p.problem, "No thread to play it on.");
        atomic_store(&p.failed, true);
    }
}

void player_pause(bool paused) {
    atomic_store(&p.paused, paused);
}

void player_seek(int64_t ms) {
    int64_t length = atomic_load(&p.duration_ms);
    if (p.running) {
        atomic_store(&p.seek_ms, ms < 0 ? 0 : length > 0 && ms > length ? length : ms);
    }
}

void player_set_volume(uint32_t percent) {
    atomic_store(&p.volume, percent > STREAMS_LEVEL_MAX ? STREAMS_LEVEL_MAX : percent);
}

void player_set_equaliser(const struct equaliser_settings *set) {
    pthread_mutex_lock(&p.mu);
    equaliser_apply(&p.eq, set);
    pthread_mutex_unlock(&p.mu);
}

void player_now(struct player_now *now) {
    bool over = atomic_load(&p.ended) || atomic_load(&p.failed);
    now->ended = atomic_load(&p.ended), now->failed = atomic_load(&p.failed);
    now->state = !p.running || over ? PLAYER_STOPPED : atomic_load(&p.paused) ? PLAYER_PAUSED : PLAYER_PLAYING;
    now->position_ms = atomic_load(&p.position_ms), now->duration_ms = atomic_load(&p.duration_ms);
    pthread_mutex_lock(&p.mu);
    memcpy(now->title, p.title, sizeof p.title);
    memcpy(now->problem, p.problem, sizeof p.problem);
    pthread_mutex_unlock(&p.mu);
}

bool player_spectrum(float bands[PLAYER_BANDS]) {
    static int16_t window[WAVE_WINDOW * 2u];
    uint32_t rate;
    bool there;
    pthread_mutex_lock(&p.mu);
    there = p.running && heard_window(&p.heard, atomic_load(&p.queued), window, WAVE_WINDOW);
    rate = p.rate;
    pthread_mutex_unlock(&p.mu);
    if (there) {
        wave_spectrum(window, 2, rate, bands);
    }
    return there;
}
