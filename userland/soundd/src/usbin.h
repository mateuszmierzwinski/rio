/* usbin — the inputs sound can be recorded from (plan K10.2): the
 * microphones the kernel lists (/proc/usbaudio, each `device: /dev/mic<n>`
 * with its `ids:` and `name:` after it), and which of them a person chose.
 * The choice is the device's ids in a one-line file, so that it follows the
 * device whatever number it has. Pure: both texts are somebody else's. */
#ifndef SOUNDD_USBIN_H
#define SOUNDD_USBIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USBIN_LIST "/proc/usbaudio"
#define USBIN_CHOICE "/etc/rio/sound-input"
#define USBIN_MAX 4u
#define USBIN_DEVICE 16u /* "/dev/mic1" and its NUL, with room */
#define USBIN_IDS 12u    /* "046d:085c" and its NUL, with room */
#define USBIN_NAME 48u

struct usbin {
    char device[USBIN_DEVICE];
    char ids[USBIN_IDS];
    char name[USBIN_NAME]; /* the device's own, or "USB microphone (ids)" */
};

/* The inputs `list` gives, in its order; how many, at most `max`. */
uint32_t usbin_list(const char *list, struct usbin *out, uint32_t max);

/* Which of them `choice` (the choice file's text: ids and a newline) names;
 * the first when it names none of them, or is NULL. */
uint32_t usbin_chosen(const struct usbin *inputs, uint32_t count, const char *choice);

/* The choice file's text for `input`. False for ids that are not ids. */
bool usbin_choice(const struct usbin *input, char *out, size_t room);

#endif
