package hci

import "encoding/binary"

// Command is the packet for one command, its kind byte first.
func Command(op Opcode, parameters []byte) ([]byte, error) {
	if len(parameters) > MaxParameters {
		return nil, ErrTooLong
	}
	packet := make([]byte, 0, 4+len(parameters))
	packet = append(packet, KindCommand, byte(op), byte(op>>8), byte(len(parameters)))
	return append(packet, parameters...), nil
}

// ParseEvent reads a packet as it comes from the device: the kind byte, the
// event's code, its length, and exactly that many parameters.
func ParseEvent(packet []byte) (Event, error) {
	if len(packet) < 3 || packet[0] != KindEvent || int(packet[2]) != len(packet)-3 {
		return Event{}, ErrNotAnEvent
	}
	return Event{Code: packet[1], Parameters: packet[3:]}, nil
}

// AnswerOf reads an event as the answer to a command: false when it is
// neither a Command Complete nor a Command Status, or is too short to be one.
func AnswerOf(e Event) (Answer, bool) {
	p := e.Parameters
	switch {
	case e.Code == EventCommandComplete && len(p) >= 4:
		return Answer{Opcode: Opcode(binary.LittleEndian.Uint16(p[1:])), Status: p[3], Return: p[4:]}, true
	case e.Code == EventCommandStatus && len(p) >= 4:
		return Answer{Opcode: Opcode(binary.LittleEndian.Uint16(p[2:])), Status: p[0]}, true
	}
	return Answer{}, false
}

// ParseLocalVersion reads what Read Local Version Information returned.
func ParseLocalVersion(ret []byte) (LocalVersion, error) {
	if len(ret) < 8 {
		return LocalVersion{}, ErrShort
	}
	return LocalVersion{
		HCIVersion:    ret[0],
		HCIRevision:   binary.LittleEndian.Uint16(ret[1:]),
		LMPVersion:    ret[3],
		Manufacturer:  binary.LittleEndian.Uint16(ret[4:]),
		LMPSubversion: binary.LittleEndian.Uint16(ret[6:]),
	}, nil
}

// ParseAddress reads what Read BD_ADDR returned.
func ParseAddress(ret []byte) (Address, error) {
	var a Address
	if len(ret) < len(a) {
		return a, ErrShort
	}
	copy(a[:], ret)
	return a, nil
}

// ParseAdvertisements reads a low-energy advertising report event: one or
// more reports, each with its kind, address, data and signal strength. An
// event that is not one gives none; one whose counts run past its end gives
// ErrShort and the reports that were whole.
func ParseAdvertisements(e Event) ([]Advertisement, error) {
	p := e.Parameters
	if e.Code != EventLEMeta || len(p) < 2 || p[0] != SubeventAdvertisingReport {
		return nil, nil
	}
	var out []Advertisement
	rest := p[2:]
	for range int(p[1]) {
		if len(rest) < 9 || len(rest) < 9+int(rest[8])+1 {
			return out, ErrShort
		}
		n := int(rest[8])
		ad := Advertisement{Kind: rest[0], AddressKind: rest[1], Data: rest[9 : 9+n], RSSI: int8(rest[9+n])} // #nosec G115 -- a signed byte as the specification gives it
		copy(ad.Address[:], rest[2:8])
		out = append(out, ad)
		rest = rest[9+n+1:]
	}
	return out, nil
}
