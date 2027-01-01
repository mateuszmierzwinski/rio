/* wifistat — what System Settings' Wi-Fi view reads and writes: the status
 * the Wi-Fi service posts (/run/wifi/status: whether a card is there, what
 * the service is doing, the networks heard) and the settings it follows
 * (/etc/rio/wifi.conf: the network to keep, the band, how the address is
 * got, whether the radio is used at all).
 *
 * The status names networks as they call themselves on the air, and either
 * file is anybody's to have written: a line too long, a number that is
 * none, a name with a control character in it and more networks than fit
 * are passed over, never believed. Pure. */
#ifndef RIO_SETTINGS_WIFISTAT_H
#define RIO_SETTINGS_WIFISTAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_STATUS_PATH "/run/wifi/status"
#define WIFI_SCAN_PATH "/run/wifi/scan" /* made: a fresh list is asked for */
#define WIFI_CONF_PATH "/etc/rio/wifi.conf"
#define WIFI_NAME 33u /* a network's name is 32 bytes at most */
#define WIFI_NETS 24u
#define WIFI_WORD 20u
#define WIFI_CONF_BYTES 288u
#define WIFI_LINE 96u /* a line for a person */

struct wifi_net {
    char name[WIFI_NAME];
    int32_t signal;  /* dBm */
    int32_t channel; /* above 14: the 5 GHz band */
    bool wpa2;       /* guarded the way this system can join */
    bool known;      /* its key is kept */
};

struct wifistat {
    bool adapter; /* a card is there and its firmware runs */
    bool off;
    char state[WIFI_WORD];
    char network[WIFI_NAME]; /* the one joined or being joined */
    int32_t channel, signal;
    char address[WIFI_WORD]; /* the card's own */
    uint32_t count;
    struct wifi_net net[WIFI_NETS];
    int32_t stations; /* of the hotspot: computers that have joined it */
};

enum wifi_band { WIFI_BAND_ANY, WIFI_BAND_5, WIFI_BAND_2G4 };

struct wificonf {
    bool off;
    char network[WIFI_NAME];
    bool keep; /* the computer's set address stays in force over Wi-Fi */
    enum wifi_band band;
    uint32_t revision; /* raised at each writing, so the same wish written again is a new one */
    /* The card as an access point (plan K11.6): while on, no network is
     * joined; the card offers one of this name, guarded by the password
     * kept for that name, on this 2.4 GHz channel (0: the usual one). */
    bool hotspot;
    char hotspot_name[WIFI_NAME];
    int32_t hotspot_channel;
    bool hotspot_portal; /* no password: who joins passes only after the welcome page (plan E4.35) */
};

/* Whether `name` may be a network's name on a line of a file: 1..32 bytes,
 * none of them a control character. */
bool wifi_name_ok(const char *name);

/* The status in n bytes of text into *out (emptied first; no card for no
 * text). True when a card is there. */
bool wifistat_parse(const char *text, size_t n, struct wifistat *out);

/* The status in a line for a person, into out. */
void wifistat_says(const struct wifistat *s, char out[WIFI_LINE]);

/* One network's line in the list, into out: its name, how well it is
 * heard, its band, and whether it is joined, saved or cannot be joined. */
void wifistat_net_line(const struct wifistat *s, const struct wifi_net *net, char *out, size_t room);

/* The settings in n bytes of text; what is missing or wrong is as if not
 * said (the radio used, no network, the address asked for, any band). */
struct wificonf wificonf_parse(const char *text, size_t n);

/* The file's text for c, into out (room WIFI_CONF_BYTES): its length, 0
 * for a network's name that may not be written. */
size_t wificonf_format(const struct wificonf *c, char *out);

#endif
