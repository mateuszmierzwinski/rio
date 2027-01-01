package main

import (
	"errors"
	"fmt"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
)

// parsePacket reads one packet as the kernel gives it: its kind, then what
// that kind carries. ok is false for an empty read, an arrival with no
// product id, and a kind this program does not know.
func parsePacket(raw []byte) (p packet, ok bool) {
	if len(raw) == 0 {
		return packet{}, false
	}
	switch raw[0] {
	case packetBytes:
		return packet{kind: packetBytes, bytes: raw[1:]}, true
	case packetCame:
		if len(raw) < 3 {
			return packet{}, false
		}
		return packet{kind: packetCame, product: uint16(raw[1]) | uint16(raw[2])<<8}, true
	case packetWent:
		return packet{kind: packetWent}, true
	}
	return packet{}, false
}

// displayName is a network's name for a list: a hidden one says so.
func displayName(ssid string) string {
	if ssid == "" {
		return "(hidden)"
	}
	return ssid
}

// parseSettings reads the service's settings file: lines of name=value,
// "network", "address" (keep or dhcp), "band" (5 or 2.4), "wifi" (off: the
// radio is left alone), "revision", and the hotspot's three ("hotspot" on,
// "hotspot_name", "hotspot_channel"); blank lines, lines that start with #
// and names it does not know are passed over. A network's name is taken as
// it stands after the "=", spaces inside it kept.
func parseSettings(text string) settings {
	var s settings
	for _, line := range strings.Split(text, "\n") {
		name, value, ok := strings.Cut(strings.TrimRight(line, "\r"), "=")
		if !ok || strings.HasPrefix(strings.TrimSpace(name), "#") {
			continue
		}
		switch strings.TrimSpace(name) {
		case "network":
			s.network = value
		case "address":
			s.keepAddress = strings.TrimSpace(value) == "keep"
		case "band":
			s.only = parseBand(strings.TrimSpace(value))
		case "wifi":
			s.off = strings.TrimSpace(value) == "off"
		case "revision":
			s.revision = strings.TrimSpace(value)
		case "hotspot":
			s.hotspot = strings.TrimSpace(value) == "on"
		case "hotspot_name":
			s.hotspotName = value
		case "hotspot_guard":
			s.hotspotOpen = strings.TrimSpace(value) == "portal"
		case "hotspot_channel":
			s.hotspotChannel = hotspotChannel(strings.TrimSpace(value))
		}
	}
	return s
}

// hotspotChannel reads a 2.4 GHz channel of 1 to 13; anything else is 0: the usual one.
func hotspotChannel(text string) int {
	n, err := strconv.Atoi(text)
	if err != nil || n < 1 || n > 13 {
		return 0
	}
	return n
}

// plainName says whether a network's name can stand on a line of its own:
// not empty, and with no control character in it. A name heard on the air
// is anybody's to have chosen, a line break in it included.
func plainName(ssid string) bool {
	for _, c := range []byte(ssid) {
		if c < 0x20 || c == 0x7f {
			return false
		}
	}
	return ssid != ""
}

// maxListed bounds the networks one status names.
const maxListed = 24

// listed makes the status' list of what was heard: each plainly named
// network once, as it was heard strongest (nets come strongest first),
// maxListed at most.
func listed(nets []aicfmac.Network, known func(ssid string) bool) []heardNetwork {
	var out []heardNetwork
	seen := map[string]bool{}
	for _, n := range nets {
		if !plainName(n.SSID) || seen[n.SSID] || len(out) == maxListed {
			continue
		}
		seen[n.SSID] = true
		out = append(out, heardNetwork{name: n.SSID, signal: int(n.RSSI), channel: aicfmac.ChannelNumber(n.MHz),
			security: fmt.Sprint(n.Security), known: known(n.SSID)})
	}
	return out
}

// formatStatus is the status file's text: name=value lines, then one
// "net=" line for each network heard (signal, channel, security, whether
// its key is kept, and the name last, since it may hold spaces).
func formatStatus(s status) string {
	word := func(on bool, yes, no string) string {
		if on {
			return yes
		}
		return no
	}
	var b strings.Builder
	fmt.Fprintf(&b, "adapter=%s\nwifi=%s\nstate=%s\n", word(s.adapter, "yes", "no"), word(s.off, "off", "on"), s.state)
	if plainName(s.network) {
		fmt.Fprintf(&b, "network=%s\nchannel=%d\nsignal=%d\n", s.network, s.channel, s.signal)
	}
	if s.adapter {
		fmt.Fprintf(&b, "address=%s\nfirmware=%s\n", s.address, strings.Map(printable, s.firmware))
	}
	if s.state == stateHotspot {
		fmt.Fprintf(&b, "stations=%d\n", s.stations)
	}
	for _, n := range s.heard {
		fmt.Fprintf(&b, "net=%d %d %s %s %s\n", n.signal, n.channel, strings.ReplaceAll(n.security, " ", "-"), word(n.known, "1", "0"), n.name)
	}
	return b.String()
}

// printable drops what is not a printable ASCII character.
func printable(r rune) rune {
	if r < 0x20 || r > 0x7e {
		return -1
	}
	return r
}

// The faults that say plainly what is wrong, and the state each shows as.
var faultStates = []struct {
	err   error
	state string
}{
	{errNoAdapter, stateNoAdapter}, {errWrongPassword, stateKeyRefused}, {errNoKey, stateNoKey},
	{errNotHeard, stateNotHeard}, {errNotWPA2, stateNotWPA2}, {errRefused, stateRefused},
}

// stateOf is the state a fault shows as.
func stateOf(err error) string {
	for _, f := range faultStates {
		if errors.Is(err, f.err) {
			return f.state
		}
	}
	return stateFault
}

// waitsForAnotherWish says whether a fault is one that trying again would
// not mend: the person has to change something first.
func waitsForAnotherWish(err error) bool {
	return errors.Is(err, errWrongPassword) || errors.Is(err, errNoKey) || errors.Is(err, errNotWPA2)
}

const firmwareTextType = 0x13 // a unit that is the firmware's own log text

// isFirmwareText says whether a transfer is the firmware's log text.
func isFirmwareText(transfer []byte) bool {
	return len(transfer) >= 4 && transfer[2]&0x7f == firmwareTextType
}

// firmwareText is that text, bounded by the length the unit states and
// with what is not printable left out.
func firmwareText(transfer []byte) string {
	if !isFirmwareText(transfer) {
		return ""
	}
	n := min(int(transfer[0])|int(transfer[1])<<8, len(transfer)-4)
	return strings.Map(func(r rune) rune {
		if r == '\n' || r == '\r' {
			return ' '
		}
		if r < 0x20 || r > 0x7e {
			return -1
		}
		return r
	}, strings.TrimSpace(string(transfer[4:4+n])))
}

// parseBand reads a band's name: "5" or "2.4"; anything else is any band.
func parseBand(text string) band {
	switch text {
	case "5":
		return only5G
	case "2.4":
		return only2G4
	}
	return anyBand
}

// sharingWord is what the kernel is told of Internet sharing for a
// settings file's text: "from <input> to <outputs>" when sharing is on and
// both are named in letters and digits, "off" otherwise.
func sharingWord(conf string) string {
	value := map[string]string{}
	for _, line := range strings.Split(conf, "\n") {
		if name, v, ok := strings.Cut(strings.TrimSpace(line), "="); ok {
			if _, said := value[name]; !said {
				value[name] = v
			}
		}
	}
	input, outputs := value["input"], value["outputs"]
	if value["sharing"] != "on" || !interfaceNames(input, 7, false) || !interfaceNames(outputs, 40, true) {
		return "off"
	}
	return "from " + input + " to " + outputs
}

// interfaceNames says whether text is 1 to `most` lower-case letters and digits, with commas when several may be named.
func interfaceNames(text string, most int, several bool) bool {
	if text == "" || len(text) > most {
		return false
	}
	for _, r := range text {
		if (r < 'a' || r > 'z') && (r < '0' || r > '9') && (!several || r != ',') {
			return false
		}
	}
	return true
}

// presentIn reads the kernel's account of the adapter: its product number
// when the account says one is there.
func presentIn(status string) (uint16, bool) {
	there, product := false, uint64(0)
	for _, line := range strings.Split(status, "\n") {
		name, value, found := strings.Cut(line, ": ")
		if !found {
			continue
		}
		switch name {
		case "present":
			there = value == "yes"
		case "product":
			product, _ = strconv.ParseUint(strings.TrimSpace(value), 16, 16)
		}
	}
	return uint16(product), there && product != 0 // #nosec G115 -- parsed as 16 bits
}
