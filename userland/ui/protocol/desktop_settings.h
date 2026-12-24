/* desktop_settings — what the user chose for the desktop, as a small text
 * file displayd watches and Preferences writes (Matt 2026-12-23: a desktop to
 * click through). One `key=value` a line:
 *
 *   clock=24        24 or 12 (with AM/PM)
 *   veil=185        how frosted windows are: 120 (clear) to 235 (milky)
 *   wallpaper=/usr/share/wallpapers/Dawn.jpg
 *                   a picture file's whole path (PNG or JPEG); absent or
 *                   empty: the desktop's own, drawn
 *   theme=spring    a live theme's word (canvas/src/theme.h): its wallpaper
 *                   and shades follow the clock, in place of `wallpaper`;
 *                   absent or empty: none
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
#define DESKTOP_SETTINGS_BYTES 512u /* the most of the file read, and the most written */
#define DESKTOP_WALLPAPER_PATH 200u /* a wallpaper's path with its NUL */
#define DESKTOP_THEME_WORD 16u     /* a theme's word with its NUL */
#define DESKTOP_VEIL_MIN 120
#define DESKTOP_VEIL_MAX 235
#define DESKTOP_VEIL_DEFAULT 185

struct desktop_settings {
    bool clock12;
    int32_t veil;
    char wallpaper[DESKTOP_WALLPAPER_PATH]; /* "": the desktop's own */
    char theme[DESKTOP_THEME_WORD];         /* "": no live theme; lowercase letters, whoever reads it decides if it names one */
};

struct desktop_settings desktop_settings_defaults(void);

/* The settings in `n` bytes of text, over the defaults. */
struct desktop_settings desktop_settings_parse(const char *text, size_t n);

/* The file's text for s, into out (room DESKTOP_SETTINGS_BYTES): its length. */
size_t desktop_settings_format(const struct desktop_settings *s, char *out);

/* This program's idea of the time zone read again from /etc/localtime
 * (System Settings writes it: apps/settings/src/tzfile.h). The C library
 * reads that file once and keeps it; this makes it look again, for a
 * program that runs on while the zone is changed. Not pure: it changes the
 * TZ variable of the environment (to that file's path, or back to unset). */
void desktop_zone_reload(void);

/* The file whoever restarts or powers off the machine writes first (the
 * reboot tool: userland/quokkaos/cmd/reboot/farewell.go), its first word the
 * action. displayd, which looks every second, then shows the words and
 * nothing else. It lives on the disk: displayd removes a stale one when it
 * starts. */
#define DESKTOP_LEAVING_PATH "/run/rio-leaving"
#define DESKTOP_LEAVING_BYTES 16u

/* What that file's n bytes ask the screen to say: restarting for
 * "restart", shutting down for "poweroff", and staying for anything else
 * (nothing is shown on a file nobody meant). */
enum desktop_leaving { DESKTOP_STAYING, DESKTOP_RESTARTING, DESKTOP_SHUTTING_DOWN };
enum desktop_leaving desktop_leaving_parse(const char *text, size_t n);

#endif
