package main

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
