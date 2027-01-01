/* wifisheet — the sheet the panel's Wi-Fi icon opens (plan P1.9): a switch
 * for Wi-Fi at the top, how it stands, a switch that makes this computer a
 * hotspot, a line, the networks heard, and a way to System Settings' Wi-Fi
 * view at the foot.
 *
 * What it shows is what the Wi-Fi service posts (wifistat.h, System
 * Settings' own reading of it); what a press means is a change to the
 * settings the service follows, or System Settings opened on a network
 * whose password has to be typed. Pure: the status and the settings in, the
 * picture and what to do out. */
#ifndef DISPLAYD_WIFISHEET_H
#define DISPLAYD_WIFISHEET_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"
#include "wifistat.h"

#define WIFISHEET_WIDTH 300
#define WIFISHEET_NETS 8u /* the networks it has room for: the strongest */

enum wifisheet_part { WIFISHEET_NOTHING, WIFISHEET_SWITCH, WIFISHEET_NETWORK, WIFISHEET_SETTINGS, WIFISHEET_HOTSPOT };

/* What a press comes to. */
enum wifisheet_deed {
    WIFISHEET_NO_DEED,
    WIFISHEET_WRITE, /* the settings in *conf changed: they are to be written */
    WIFISHEET_OPEN,  /* System Settings' Wi-Fi view is to be opened, on the network `name` when it is not "" */
};

/* How tall the sheet is for this status. */
int32_t wifisheet_height(const struct wifistat *s);

/* What the place (x, y), counted from the sheet's corner, is; for a network
 * its place in the list into *index. */
enum wifisheet_part wifisheet_part_at(const struct wifistat *s, int32_t x, int32_t y, uint32_t *index);

/* A press on that part: the switch turns Wi-Fi off or on; the hotspot's
 * switch turns the hotspot off, or on when its name was given before (its
 * name and password are given in System Settings, which a first press
 * opens); a network whose
 * key is kept is the one to join; one whose key is not kept, and the foot,
 * open System Settings (the password is typed there). *conf is the
 * settings as they are, changed when the deed is WIFISHEET_WRITE; `name`
 * (room WIFI_NAME) is the network System Settings is to show. */
enum wifisheet_deed wifisheet_press(const struct wifistat *s, enum wifisheet_part part, uint32_t index, struct wificonf *conf,
                                    char name[WIFI_NAME]);

/* The sheet's picture into `surface` (WIFISHEET_WIDTH x wifisheet_height):
 * the row under the pointer picked out. */
void wifisheet_draw(struct canvas *surface, const struct canvas_font *font, const struct wifistat *s, enum wifisheet_part lit,
                    uint32_t lit_index);

/* The Wi-Fi mark, small, with its foot's middle at (x, y + 10): three arcs
 * drawn as bars of growing width over a dot; `bars` of them (0..3) in `ink`,
 * the rest in `dim`. The panel's icon and each network's strength. */
void wifisheet_mark(struct canvas *c, int32_t x, int32_t y, uint32_t bars, canvas_color ink, canvas_color dim);

/* How many bars a signal of so many dBm is worth: 3 strong, 2 good, 1 weak. */
uint32_t wifisheet_bars(int32_t dbm);

#endif
