package main

import "strings"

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

// settings are what the service is told to do: which network to keep the
// system on, and whether the computer's set address stays in force there.
type settings struct {
	network     string
	keepAddress bool
}

// parseSettings reads the service's settings file: lines of name=value,
// "network" and "address" (keep or dhcp); blank lines, lines that start
// with # and names it does not know are passed over. A network's name is
// taken as it stands after the "=", spaces inside it kept.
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
		}
	}
	return s
}
