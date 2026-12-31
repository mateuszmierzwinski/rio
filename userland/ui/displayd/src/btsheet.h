/* btsheet — the sheet the panel's Bluetooth icon opens (Matt, 2026-12-30,
 * plan P1.8): a switch for Bluetooth at the top, this device, a line, then
 * the devices in range to connect to.
 *
 * What it shows is what the Bluetooth service wrote into its status file
 * (btstatus.h); what a press means goes back to the service as one command
 * line. Switching Bluetooth on asks for a search for devices (Matt,
 * 2026-12-31). Pure: the status in, the picture and the command out. */
#ifndef DISPLAYD_BTSHEET_H
#define DISPLAYD_BTSHEET_H

#include <stdbool.h>
#include <stdint.h>

#include "btstatus.h"
#include "canvas.h"
#include "text.h"

#define BTSHEET_WIDTH 280
#define BTSHEET_COMMAND 40u /* room for the longest command line and its end */

/* How tall the sheet is for this state: the switch, this device, the
 * devices (or one line saying there are none, or that it is off), a note. */
int32_t btsheet_height(const struct btstatus *s);

enum btsheet_part { BTSHEET_NOTHING, BTSHEET_SWITCH, BTSHEET_DEVICE };

/* What the place (x, y), counted from the sheet's corner, is; for a device
 * its place in the list into *index. */
enum btsheet_part btsheet_part_at(const struct btstatus *s, int32_t x, int32_t y, uint32_t *index);

/* The command line a press on that part gives the service, into `out`:
 * "enable" or "disable" for the switch (whichever it is not), "connect" and
 * the address for a device. False, with out empty, when there is none. */
bool btsheet_command(const struct btstatus *s, enum btsheet_part part, uint32_t index, char out[BTSHEET_COMMAND]);

/* The sheet's picture into `surface` (BTSHEET_WIDTH x btsheet_height): the
 * row under the pointer picked out (`lit` a part, `lit_index` its device). */
void btsheet_draw(struct canvas *surface, const struct canvas_font *font, const struct btstatus *s, enum btsheet_part lit,
                  uint32_t lit_index);

#endif
