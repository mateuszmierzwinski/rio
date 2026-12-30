/* soundout — where the sound server plays: the board's jack, or a USB sound
 * device (plan K10.2).
 *
 * The outputs are what the kernel says there are (`/proc/usbaudio`, one
 * `device:` line for each USB sound device with its `ids:` after it) and
 * the jack, which is always there. The choice is the `-d` of soundd's
 * options in `/etc/conf.d/soundd`, which the Sound view rewrites before it
 * restarts the server. Both files are text somebody else wrote: a device
 * that is not `/dev/pcm` and one digit is not a device. Pure. */
#ifndef RIO_SETTINGS_SOUNDOUT_H
#define RIO_SETTINGS_SOUNDOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SOUNDOUT_CONF "/etc/conf.d/soundd"
#define SOUNDOUT_KERNEL "/proc/usbaudio"
#define SOUNDOUT_JACK "/dev/pcm0"
#define SOUNDOUT_MAX 4u
#define SOUNDOUT_DEVICE 16u /* "/dev/pcm0" and its NUL, with room */
#define SOUNDOUT_NAME 48u

#define SOUNDOUT_IDS 12u /* "041e:3232" and its NUL, with room */

struct soundout {
    char device[SOUNDOUT_DEVICE];
    char ids[SOUNDOUT_IDS]; /* a USB device's vendor and product; "" for the jack */
    char name[SOUNDOUT_NAME]; /* "Headphone jack", "USB sound device (041e:3232)" */
};

/* The outputs: the jack first, then each USB device `kernel_text` lists
 * (NULL: none). How many, at most `max`. */
uint32_t soundout_list(const char *kernel_text, struct soundout *out, uint32_t max);

/* Which of the `count` outputs soundd's options in `conf_text` choose: the
 * USB device they name by its ids (-u), **wherever it is numbered now** (a
 * webcam plugged in moves a sound card from /dev/pcm1 to /dev/pcm2), or the
 * device they name by its path (-d). 0, the jack, when they name none, the
 * text is NULL, or what they name is not among the outputs. */
uint32_t soundout_chosen(const char *conf_text, const struct soundout *outputs, uint32_t count);

/* The whole of the options file for playing through `o`: a USB device by
 * its ids when it has them, by its path without. False, and nothing
 * written, when it is no device or `room` is too small. */
bool soundout_conf(const struct soundout *o, char *out, size_t room);

/* Whether `device` is `/dev/pcm` and one digit. */
bool soundout_is_device(const char *device);

#endif
