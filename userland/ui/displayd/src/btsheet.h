/* btsheet — the sheet the panel's Bluetooth icon opens (Matt, 2026-12-30,
 * plan P1.8): a switch for Bluetooth at the top, this device, a line, then
 * the devices in range to connect to.
 *
 * What it shows is what the Bluetooth service wrote into its status file
 * (userland/quokkaos/internal/btstate: "present", "enabled", "address",
 * "note" and "device" lines); what a press means goes back to the service
 * as one command line. Pure: the file's text in, the picture and the
 * command out. The text is read as any file's is: lines too long, numbers
 * that are none and more devices than fit are passed over, never believed. */
#ifndef DISPLAYD_BTSHEET_H
#define DISPLAYD_BTSHEET_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define BTSHEET_WIDTH 280
#define BTSHEET_DEVICES 8u
#define BTSHEET_ADDRESS 18u /* "aa:bb:cc:dd:ee:ff" and its end */
#define BTSHEET_NAME 49u
#define BTSHEET_NOTE 96u
#define BTSHEET_COMMAND 40u /* room for the longest command line and its end */

struct btsheet_device {
    char address[BTSHEET_ADDRESS];
    char name[BTSHEET_NAME];
    bool connected;
    bool paired; /* its keys are kept */
};

struct btsheet_state {
    bool present, enabled;
    char address[BTSHEET_ADDRESS];
    char note[BTSHEET_NOTE];
    uint32_t count;
    struct btsheet_device device[BTSHEET_DEVICES];
};

/* The status file's text read into *out (emptied first). True when the
 * text says a controller is present. NULL text: nothing present. */
bool btsheet_parse(const char *text, struct btsheet_state *out);

/* How tall the sheet is for this state: the switch, this device, the
 * devices (or one line saying there are none, or that it is off), a note. */
int32_t btsheet_height(const struct btsheet_state *s);

enum btsheet_part { BTSHEET_NOTHING, BTSHEET_SWITCH, BTSHEET_DEVICE };

/* What the place (x, y), counted from the sheet's corner, is; for a device
 * its place in the list into *index. */
enum btsheet_part btsheet_part_at(const struct btsheet_state *s, int32_t x, int32_t y, uint32_t *index);

/* The command line a press on that part gives the service, into `out`:
 * "enable" or "disable" for the switch (whichever it is not), "connect" and
 * the address for a device. False, with out empty, when there is none. */
bool btsheet_command(const struct btsheet_state *s, enum btsheet_part part, uint32_t index, char out[BTSHEET_COMMAND]);

/* The sheet's picture into `surface` (BTSHEET_WIDTH x btsheet_height): the
 * row under the pointer picked out (`lit` a part, `lit_index` its device). */
void btsheet_draw(struct canvas *surface, const struct canvas_font *font, const struct btsheet_state *s, enum btsheet_part lit,
                  uint32_t lit_index);

#endif
