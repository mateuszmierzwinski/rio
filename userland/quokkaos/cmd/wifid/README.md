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
```

With no network named the service waits. Keys are in `/var/lib/wifi`, readable by root alone: what a password
and a network's name make, never the password.

## One network at a time

The kernel's stack has one interface. While the service holds a link the network is carried by Wi-Fi and the
wired card is not listened to; when the link ends the wired card has the network again as it was. Both at once
is the second interface's work (plan K11.1).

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
