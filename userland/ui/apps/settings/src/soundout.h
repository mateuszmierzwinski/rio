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

struct soundout {
    char device[SOUNDOUT_DEVICE];
    char name[SOUNDOUT_NAME]; /* "Headphone jack", "USB sound device (041e:3232)" */
};

/* The outputs: the jack first, then each USB device `kernel_text` lists
 * (NULL: none). How many, at most `max`. */
uint32_t soundout_list(const char *kernel_text, struct soundout *out, uint32_t max);

/* The device soundd's options in `conf_text` name with -d; the jack when
 * they name none, or the text is NULL, or what they name is no device. */
void soundout_chosen(const char *conf_text, char device[SOUNDOUT_DEVICE]);

/* The whole of the options file for playing through `device`. False, and
 * nothing written, when `device` is no device or `room` is too small. */
bool soundout_conf(const char *device, char *out, size_t room);

/* Whether `device` is `/dev/pcm` and one digit. */
bool soundout_is_device(const char *device);

#endif
