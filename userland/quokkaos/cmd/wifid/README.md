# wifid: the board's Wi-Fi

RIO's own Wi-Fi for the AICSemi AIC8800 USB adapter that came with the board (plan K10.6).

| Part | Where | What it does |
|---|---|---|
| Kernel transport | `/dev/wifi` (`kernel/src/kernel/usbwifi.c`, `core/wifiusb.h`) | The adapter's USB endpoints in one holder's hands; word of the adapter coming and going. |
| Kernel data path | `core/wififrame.c`, `kernel/net.c` | Once the service says the link is up: Ethernet frames to and from the firmware's format, and the system's one network interface carried by Wi-Fi instead of the wired card. |
| Firmware upload | `internal/aicboot` | The boot ROM's messages, the maker's files cut into them. |
| Station | `internal/aicfmac` | The running firmware brought up, scan, join, keys, the data frames of the key handshake. |
| Key handshake | `internal/wpa` | WPA2 with a pre-shared key and CCMP, from IEEE 802.11. |
| Service | this directory | Joins the network named in `/etc/rio/wifi.conf`, keeps the link, joins again when it is lost. |

## Use

```
wifid                               list the networks heard
wifid -password <name> < password   keep a network's key (the password is read from standard input and kept nowhere)
wifid -join <name> [-keep-address] [-hold 60s]
wifid -service                      what /etc/init.d/wifid runs: settings from /etc/rio/wifi.conf
wifid -off                          the adapter back to waiting for its firmware: its radio off
```

`/etc/rio/wifi.conf`:

```
network=<the network's name>
address=keep        # the computer's set address stays in force over Wi-Fi; "dhcp" asks the network for one
band=5              # optional: join only on 5 GHz ("2.4": only there); without it 5 GHz is preferred unless much weaker
wifi=off            # optional: the radio is left alone (no network joined, none listened for)
revision=7          # optional: a number whoever writes the file raises, so the same wish written again is a new one
hotspot=on          # optional: the card is an access point (below); no network is joined meanwhile
hotspot_name=<the name the hotspot's network has>
hotspot_channel=6   # optional: 1 to 13 on 2.4 GHz; 6 when not given
hotspot_guard=wpa2  # or "portal": no password, and guests pass only after RIO's welcome page (cmd/portald)
```

The service follows the file as it changes: it looks at it about once a second, leaves the network it is on and
does what the file now says, with no restart. With no network named it listens for networks and waits. Keys are in
`/var/lib/wifi`, readable by root alone: what a password and a network's name make, never the password.

## What it says of itself

System Settings' Wi-Fi view (`userland/ui/apps/settings`, `wifistat.h`) writes the settings file and reads
`/run/wifi/status`, which the service writes whole at each change:

```
adapter=yes|no      # a card is there and its firmware runs
wifi=on|off
state=joined        # or no-adapter, off, idle, joining, no-key, wrong-password, not-heard, not-wpa2, refused, fault, stopped,
                    # hotspot (with stations=<n>), hotspot-no-key
network=<name>      # the one joined or being joined, with channel= and signal=
address=<the card's own>
net=<signal> <channel> <security> <1 when its key is kept> <name>     # one line a network heard, 24 at most

While no network is joined the networks are heard anew every 20 s; a file made at `/run/wifi/scan` asks for a
fresh list at once (while joined too: the radio leaves its channel for about two seconds). A network's name is
whatever its owner chose: one with a control character in it is never listed, so no name can add a line of its
own to the status.

A password the access point does not accept shows as the access point not going on with the key handshake.
A weak signal can look the same, so the service says `wrong-password` and still tries again every minute.

## One network at a time

The kernel's stack has one interface. While the service holds a link the network is carried by Wi-Fi and the
wired card is not listened to; when the link ends the wired card has the network again as it was. Both at once
is the second interface's work (plan K11.1).

## The card as a hotspot (plan K11.6)

With `hotspot=on` the card offers a network of its own instead of joining one: WPA2 with a password, CCMP, on a
2.4 GHz channel. Its password is kept like any network's: `wifid -password <the hotspot's name> < password`; System
Settings' Wi-Fi view and the panel's Wi-Fi sheet do both. Who joins gets an address and the Internet from Internet
sharing (`/etc/rio/sharing.conf` with `outputs=wlan0`), which the service puts in force anew when the hotspot comes
and goes (it tells the kernel itself, as `rio-network policy` does: `-sharing`, `-sharing-kernel`).

The firmware only sends the beacon it is given and ciphers traffic. The rest is here and in the kernel:

| Step | Who |
|---|---|
| The card's one interface made an access point's; the beacon (name, rates, channel, RSN element) given; the network started; the key for frames to everybody made and installed | `hotspot.begin` |
| Probe requests for this network answered; authentication (the open kind) answered; association requests read and answered, a station told to the firmware (`internal/aicfmac`, `ap.go`, `apframes.go`) | `hotspot.management`, `associate` |
| The key handshake, the access point's side (`internal/wpa`, `authenticator.go`); a station's key installed and its port opened | `hotspot.keyFrame`, `letIn` |
| Frames to the station its address names, frames to everybody, frames from one station to another | the kernel (`core/wififrame.c`, `kernel/usbwifi.c`), told of each station |
| A station that left, was lost by the firmware, never answers, or keeps proving a wrong password: forgotten | `hotspot.remove` |

The status says `state=hotspot`, the network's name and channel, and `stations=<how many have joined>`.
`state=hotspot-no-key` when no name is given or no password kept.

**Seen on the board (2026-12-31):** the firmware takes the access point's start and says it runs; it hands probe
requests and other networks' beacons up; switching the hotspot off gives the card back to the network it was on
before. A laptop in another room listed the network once (channel 6, WPA2, signal 32 of 100) and not again in some
twenty later scans, with or without a password: **whether the beacon is steadily on the air is not settled**, and
nothing else here could scan (it wants a phone next to the board). **Not seen: a device joining.** The joining, the key handshake and the traffic are
tested against a simulated phone (`hotspot_test.go`) and the station side of this same code, not against a real one.

Not built for the hotspot: 5 GHz, 802.11n rates and QoS (stations are added as plain ones: 54 Mb/s at the most),
holding frames for stations that sleep (the firmware's notices of sleep are passed over; a phone that dozes may
stall), a second interface so that the card is a station and a hotspot at once, WPA3, more than eight stations.

## Firmware

Fetched, never committed: `tools/firmware/fetch_aic8800.sh` puts it in `firmware/aic8800/`, and it goes to the
board's `/lib/firmware/aic8800/`. AICSemi states no licence for the files. A chip of revision U03, sub-revision
0x20 (the board's) also wants `rom_fix_u03_20.bin`, which that script makes from the maker's source.

## Measured on the board (2026-12-31, the home network, 5 GHz)

| What | Figure |
|---|---|
| Firmware upload and start | 4.7 s |
| From the service's start to the network on Wi-Fi | about 10 s |
| Pings answered, 0.2 s apart | 100 of 100, 6 ms on average |
| 20 MB to the board over ssh | 30 s, checksum right |
| 2.6 MB from the board over ssh | 3.1 s |
| Pings 0.5 s apart for 20 minutes | 2,399 of 2,400 answered, the link never lost |

Once, in a ten-minute run of the same pings, the adapter went back to waiting for its firmware by itself; the
service had it joined again 14 s later. It has not been seen again in four further runs (12 minutes idle after a
fresh start, 11 minutes on each band, 20 minutes of pings) and its cause is not known. The service writes down
what the firmware says unasked while a link is kept, for when it happens again.

## Not built

- WPA3, WPA2-Enterprise, open and WEP networks.
- Received frames put back in order, and fragments joined: they are passed as they come.
- Roaming between access points while joined; the Wi-Fi tray (plan P1.9).
- A cable plugged in after a start without one is not noticed.
