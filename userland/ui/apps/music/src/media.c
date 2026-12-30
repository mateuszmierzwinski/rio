#include "media.h"

#include <libavutil/dict.h>
#include <stdio.h>

#include "label.h"
#include "playlist.h"

AVFormatContext *media_open(const char *path) {
    char url[PLAYLIST_PATH + 8u];
    AVFormatContext *file = NULL;
    AVDictionary *options = NULL;
    snprintf(url, sizeof url, "file:%s", path);
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    if (avformat_open_input(&file, url, NULL, &options) < 0) {
        file = NULL;
    }
    av_dict_free(&options);
    if (file != NULL && avformat_find_stream_info(file, NULL) < 0) {
        avformat_close_input(&file);
    }
    return file;
}

int64_t media_duration_ms(const AVFormatContext *file) {
    return file->duration != AV_NOPTS_VALUE && file->duration >= 0 ? file->duration / (AV_TIME_BASE / 1000) : -1;
}

int media_sound_stream(AVFormatContext *file) {
    int stream = av_find_best_stream(file, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    return stream >= 0 ? stream : -1;
}

/* A tag's text from the file's own tags, else from its sound stream's (Ogg keeps them there); NULL without. */
static const char *tag(const AVFormatContext *file, int stream, const char *name) {
    const AVDictionaryEntry *e = av_dict_get(file->metadata, name, NULL, 0);
    if (e == NULL && stream >= 0) {
        e = av_dict_get(file->streams[stream]->metadata, name, NULL, 0);
    }
    return e != NULL ? e->value : NULL;
}

void media_title(const AVFormatContext *file, int stream, const char *path, char *out, size_t room) {
    label_title(tag(file, stream, "artist"), tag(file, stream, "title"), path, out, room);
}
