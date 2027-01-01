/* printersconf — the print service's printers as System Settings' Printers
 * view reads them (plan E5.7): /etc/rio/printers.conf, which gcupsd writes
 * and lpadmin changes. One `key=value` a line:
 *
 *   default=<name>
 *   printer=<name> <driver> <address>
 *
 * A line that is neither, or a name that is not letters, digits, - and _,
 * is left out. Pure. */
#ifndef RIO_SETTINGS_PRINTERSCONF_H
#define RIO_SETTINGS_PRINTERSCONF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PRINTERS_CONF_PATH "/etc/rio/printers.conf"
#define PRINTERS_MOST 16u
#define PRINTER_NAME 64u
#define PRINTER_DRIVER 16u
#define PRINTER_ADDRESS 128u

struct printer {
    char name[PRINTER_NAME];
    char driver[PRINTER_DRIVER];
    char address[PRINTER_ADDRESS];
};

struct printersconf {
    struct printer printer[PRINTERS_MOST];
    uint32_t printers;
    char chosen[PRINTER_NAME]; /* the default one's name; empty for none */
};

/* The file's text as its printers. */
struct printersconf printersconf_parse(const char *text, size_t length);

/* Whether a name is one the print service takes: 1 to 63 letters, digits, - or _. */
bool printersconf_name_ok(const char *name);

/* A printer's address as the person typed it, made whole into `out`
 * (PRINTER_ADDRESS bytes): "192.168.1.9" or "printer.local" becomes
 * "ipp://192.168.1.9/ipp/print"; one that begins ipp:// or http:// is kept.
 * False for an empty one, one with a space or a control character in it,
 * or one too long. */
bool printersconf_address(const char *typed, char *out);

#endif
