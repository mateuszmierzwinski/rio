/* media — a file opened as music with the system's FFmpeg (plan E4.15):
 * the one way the Music player opens anything, shared by the thread that
 * plays and the one that looks up durations. Only ever for reading, and
 * only as a file: a playlist's line that names a network address or one of
 * FFmpeg's other protocols is not followed. */
#ifndef RIO_MUSIC_MEDIA_H
#define RIO_MUSIC_MEDIA_H

#include <libavformat/avformat.h>
#include <stddef.h>
#include <stdint.h>

/* The file at `path` opened and its streams found, or NULL. Closed with
 * avformat_close_input. */
AVFormatContext *media_open(const char *path);

/* How long it plays, in ms; -1 when the file does not say. */
int64_t media_duration_ms(const AVFormatContext *file);

/* The index of its sound, or -1 for a file with none. */
int media_sound_stream(AVFormatContext *file);

/* What it is called (label_title): its tags' artist and title, the file's
 * or its sound stream's, else the name in `path`. */
void media_title(const AVFormatContext *file, int stream, const char *path, char *out, size_t room);

#endif
