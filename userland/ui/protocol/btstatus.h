/* btstatus — what the Bluetooth service says of itself in its status file
 * (userland/quokkaos/internal/btstate: "present", "enabled", "searching",
 * "address", "note" and "device" lines), read by whoever shows it: the
 * panel's Bluetooth sheet and System Settings' Bluetooth view. What either
 * asks of the service goes back as one command line, a file in its
 * commands directory.
 *
 * The reading is pure. The text is read as any file's is: lines too long, numbers that are
 * none and more devices than fit are passed over, never believed. */
#ifndef RIO_BTSTATUS_H
#define RIO_BTSTATUS_H

#include <stdbool.h>
#include <stdint.h>

#define BTSTATUS_PATH "/run/bluetoothd.status"
#define BTSTATUS_COMMANDS "/run/bluetoothd.cmd.d"
#define BTSTATUS_DEVICES 16u /* as many as the service lists */
#define BTSTATUS_ADDRESS 18u /* "aa:bb:cc:dd:ee:ff" and its end */
#define BTSTATUS_NAME 49u
#define BTSTATUS_NOTE 96u

struct btstatus_device {
    char address[BTSTATUS_ADDRESS];
    char name[BTSTATUS_NAME];
    bool connected;
    bool paired; /* its keys are kept */
};

struct btstatus {
    bool present, enabled;
    bool searching; /* a search a person asked for is going on */
    char address[BTSTATUS_ADDRESS];
    char note[BTSTATUS_NOTE];
    uint32_t count;
    struct btstatus_device device[BTSTATUS_DEVICES];
};

/* The status file's text read into *out (emptied first). True when the
 * text says a controller is present. NULL text: nothing present. */
bool btstatus_parse(const char *text, struct btstatus *out);

/* One command for the service: a file in its commands directory `dir`,
 * written under a hidden name and renamed, so the service never reads half
 * of one. `who` is a letter of the asker's own and `serial` a number it
 * counts up, so two askers' files never have one name. False when it could
 * not be written. */
bool btstatus_tell(const char *dir, char who, uint32_t serial, const char *command);

#endif
