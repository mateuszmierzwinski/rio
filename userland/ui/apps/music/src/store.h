/* store — the Music player's files (plan E4.15): its settings in
 * $HOME/.config/rio/music.conf and playlists as .m3u files, read whole and
 * bounded, written atomically (a new file beside the old one, moved over it
 * when it is complete: a crash or a full disk leaves the old one). What the
 * bytes mean is conf.h's and playlist.h's. */
#ifndef RIO_MUSIC_STORE_H
#define RIO_MUSIC_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "conf.h"
#include "playlist.h"

#define STORE_CONF_MOST (64u << 10)    /* a settings file longer than this is not read */
#define STORE_PLAYLIST_MOST (4u << 20) /* nor a playlist longer than PLAYLIST_MAX lines of PLAYLIST_PATH bytes */

/* The file's bytes, allocated, `*n` of them; NULL when it is not there,
 * not a regular file, cannot be read, or holds more than `most` bytes. */
char *store_read(const char *path, size_t most, size_t *n);

/* `n` bytes as the file at `path`, atomically, its folders made when they
 * are not there. False (the file as it was) when anything failed. */
bool store_write(const char *path, const char *bytes, size_t n);

/* The settings from $HOME/.config/rio/music.conf; the defaults without it. */
void store_load_conf(struct conf *c);

/* The settings written there; the file and its folders are made when absent. */
bool store_save_conf(const struct conf *c);

/* The entries of the .m3u file at `path` added to the list; how many. */
uint32_t store_load_playlist(struct playlist *p, const char *path);

bool store_save_playlist(const struct playlist *p, const char *path);

/* Whether the name ends in .m3u or .m3u8, in any case. */
bool store_is_playlist(const char *path);

#endif
