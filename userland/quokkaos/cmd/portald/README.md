# portald: the hotspot's welcome page

Plan E4.35. Matt, 2026-12-31: "In AP mode when internet comes via Ethernet port and computers are connected via WiFi
add also auth options using WPA2 and Captive portal. Make captive portal RIO branded with logotypes etc."

A hotspot (plan K11.6, `cmd/wifid`) has one of two ways in, chosen in System Settings > Wi-Fi, "Way in":
a password (WPA2), or **RIO's welcome page with no password**. With the page, anybody may join the network, and
reaches nothing but this computer until they press Connect on the page.

| Part | Where | What it does |
|---|---|---|
| The gate | the kernel (`core/net/net_share.c`, `/proc/net/portal`) | On a gated shared interface nothing of a computer passes until it is admitted; what is for this computer itself is not the gate's. The address giver names this computer as the guests' name service and tells them where the page is (DHCP option 114, RFC 8910). |
| Who sets the gate | `wifid` | `on wlan0` once an open hotspot is up and Internet sharing is in force, `off` when it ends. |
| The name service | `names.go`, UDP 53 | A guest not yet through gets the page's address for every name, kept for no time; one who is through gets the network's own answers. |
| The page | `controller.go`, `web/`, TCP 80 | Whatever a guest asks for is answered with the way to the page, by this computer's address; the page has RIO's logo and colours and one button. Connect admits the computer that pressed it. |

A phone that joins asks a test address of its maker's, is sent to the page, and shows it by itself.
`/etc/rio/portal.txt`, when there, is the owner's own words for the page (plain text, 2,000 characters at the most).

## What it will not do, on purpose

- **Nobody who is not a guest is answered**, by either door: not the house's network, not this computer itself. With
  the gate off both doors answer nobody.
- **The way to the page is this computer's own address**, never a name or a path the request gave (no open redirect).
- **Only the address that pressed Connect is admitted**; nothing in the request can name another.
- **The name service is no amplifier**: an answer is at most sixteen bytes longer than its query, and a query with
  more than one question, a pointer for a name, or more than 512 bytes gets none.
- The owner's words are put on the page as text, never as markup.

`cve_test.go` tries these as an attacker would.

## Checked, and not

Checked on the board (2026-12-31): the service runs from boot and answers nobody while the gate is off; with an open
hotspot switched on, the kernel says `portal: on, interface wlan0, address 10.42.3.1` and sharing `from eth0 to wlan0`
is in force; switched off, both are off again.

**Not checked: a guest.** No device joined the hotspot (see `cmd/wifid/README.md`: whether the hotspot's beacon is
steadily on the air is itself not settled), so the page has not been seen on a phone, and nobody has pressed Connect
for real. The page, the name service and the gate are tested on the laptop with made requests.

Known limits: the gate knows a guest by its address, so a guest who takes another's address passes as that one
(an open network has no keys to tell them apart); the page is HTTP, as every such page is, so a phone that asks
only for HTTPS sites sees it through its own "sign in to network" notice and not in the browser; 32 guests.
