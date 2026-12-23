/* desktop_settings — what the user chose for the desktop, as a small text
 * file displayd watches and Preferences writes (Matt 2026-12-23: a desktop to
 * click through). One `key=value` a line:
 *
 *   clock=24        24 or 12 (with AM/PM)
 *   veil=185        how frosted windows are: 120 (clear) to 235 (milky)
 *
 * The file is anybody's to have written: a line it does not know, a value
 * out of range and bytes that are not text are skipped, each setting keeping
 * its default; nothing is read past the bytes given. Pure. */
#ifndef RIO_DESKTOP_SETTINGS_H
#define RIO_DESKTOP_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DESKTOP_SETTINGS_PATH "/etc/rio/desktop.conf"
#define DESKTOP_SETTINGS_BYTES 256u /* the most of the file read, and the most written */
#define DESKTOP_VEIL_MIN 120
#define DESKTOP_VEIL_MAX 235
#define DESKTOP_VEIL_DEFAULT 185

struct desktop_settings {
    bool clock12;
    int32_t veil;
};

struct desktop_settings desktop_settings_defaults(void);

/* The settings in `n` bytes of text, over the defaults. */
struct desktop_settings desktop_settings_parse(const char *text, size_t n);

/* The file's text for s, into out (room DESKTOP_SETTINGS_BYTES): its length. */
size_t desktop_settings_format(const struct desktop_settings *s, char *out);

#endif
