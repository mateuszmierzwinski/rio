package hci

import (
	"encoding/binary"
	"encoding/hex"
	"strings"
)

// Command is the packet for one command, its kind byte first.
func Command(op Opcode, parameters []byte) ([]byte, error) {
	if len(parameters) > MaxParameters {
		return nil, ErrTooLong
	}
	packet := make([]byte, 0, 4+len(parameters))
	packet = append(packet, KindCommand)
	packet = binary.LittleEndian.AppendUint16(packet, uint16(op))
	packet = append(packet, byte(len(parameters))) // #nosec G115 -- at most MaxParameters, checked above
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

// LECreateConnection is the parameters that ask for a link to one device: a
// scan that hears it promptly, then a connection that is asked every 30 to
// 50 ms and is given up after two seconds of silence.
func LECreateConnection(peer Address, peerKind byte) []byte {
	p := []byte{0x60, 0x00, 0x30, 0x00, 0x00, peerKind} // scan 30 ms of every 60; this one device, not the filter list
	p = append(p, peer[:]...)
	p = append(p, 0x00)                               // our public address
	p = append(p, 0x18, 0x00, 0x28, 0x00, 0x00, 0x00) // every 30 to 50 ms, no events skipped
	return append(p, 0xc8, 0x00, 0x00, 0x00, 0x00, 0x00)
}

// ParseLEConnection reads an LE Connection Complete event: the connection,
// and the status it came with (0 for one that was made). False for any
// other event or one too short.
func ParseLEConnection(e Event) (Connection, byte, bool) {
	p := e.Parameters
	if e.Code != EventLEMeta || len(p) < 19 || p[0] != SubeventConnectionComplete {
		return Connection{}, 0, false
	}
	c := Connection{
		Handle:      binary.LittleEndian.Uint16(p[2:]) & 0x0fff,
		PeerKind:    p[5],
		Interval:    binary.LittleEndian.Uint16(p[12:]),
		Supervision: binary.LittleEndian.Uint16(p[16:]),
	}
	copy(c.Peer[:], p[6:12])
	return c, p[1], true
}

// ParseDisconnection reads a Disconnection Complete event: whose connection
// ended and why. False for any other event, one too short, or one that
// reports a disconnection that failed.
func ParseDisconnection(e Event) (handle uint16, reason byte, ok bool) {
	p := e.Parameters
	if e.Code != EventDisconnectionComplete || len(p) < 4 || p[0] != 0 {
		return 0, 0, false
	}
	return binary.LittleEndian.Uint16(p[1:]) & 0x0fff, p[3], true
}

// ParseCompleted reads a Number Of Completed Packets event: for each
// connection, how many of the host's packets are gone from the controller's
// buffers. Entries past the event's end are left out.
func ParseCompleted(e Event) []Completed {
	p := e.Parameters
	if e.Code != EventCompletedPackets || len(p) < 1 {
		return nil
	}
	var out []Completed
	for rest := p[1:]; len(out) < int(p[0]) && len(rest) >= 4; rest = rest[4:] {
		out = append(out, Completed{Handle: binary.LittleEndian.Uint16(rest) & 0x0fff, Packets: binary.LittleEndian.Uint16(rest[2:])})
	}
	return out
}

// ParseLEBufferSize reads what LE Read Buffer Size returned.
func ParseLEBufferSize(ret []byte) (BufferSize, error) {
	if len(ret) < 3 {
		return BufferSize{}, ErrShort
	}
	return BufferSize{PacketBytes: binary.LittleEndian.Uint16(ret), Packets: uint16(ret[2])}, nil
}

// The packet boundary flags of a data packet, in bits 12 and 13 of its first field.
const (
	boundaryFirstFromHost = 0x0 << 12 // a frame's first piece, host to controller
	boundaryContinuation  = 0x1 << 12
	boundaryFirstToHost   = 0x2 << 12 // a frame's first piece, controller to host
)

// DataPacket is the packet for one piece of data to a connection, its kind byte first.
func DataPacket(d Data) ([]byte, error) {
	if len(d.Payload) > MaxData {
		return nil, ErrTooLong
	}
	field := d.Handle&0x0fff | boundaryContinuation
	if d.First {
		field = d.Handle&0x0fff | boundaryFirstFromHost
	}
	packet := make([]byte, 0, 5+len(d.Payload))
	packet = append(packet, KindData)
	packet = binary.LittleEndian.AppendUint16(packet, field)
	packet = binary.LittleEndian.AppendUint16(packet, uint16(len(d.Payload))) // #nosec G115 -- at most MaxData, checked above
	return append(packet, d.Payload...), nil
}

// ParseData reads a data packet as it comes from the device: the kind byte,
// the connection and flags, a length, and exactly that many bytes.
func ParseData(packet []byte) (Data, error) {
	if len(packet) < 5 || packet[0] != KindData || int(binary.LittleEndian.Uint16(packet[3:])) != len(packet)-5 {
		return Data{}, ErrNotData
	}
	field := binary.LittleEndian.Uint16(packet[1:])
	return Data{Handle: field & 0x0fff, First: field&0x3000 == boundaryFirstToHost, Payload: packet[5:]}, nil
}

// AddressFromText reads an address as people write it, six pairs of hex
// digits with colons between, highest byte first ("a1:b2:c3:d4:e5:f6").
func AddressFromText(text string) (Address, error) {
	var a Address
	raw, err := hex.DecodeString(strings.ReplaceAll(text, ":", ""))
	if err != nil || len(raw) != len(a) || len(text) != 17 {
		return a, ErrNotAnAddress
	}
	for i, b := range raw {
		a[len(a)-1-i] = b
	}
	return a, nil
}

// showable makes a name another device chose safe to put on a line of a
// file or a menu: printable ASCII and valid UTF-8 letters kept, every
// control character (a new line above all) made a space, cut to MaxName.
func showable(raw []byte) string {
	text := strings.ToValidUTF8(string(raw), "")
	out := make([]rune, 0, len(text))
	for _, r := range text {
		if r < 0x20 || r == 0x7f {
			r = ' '
		}
		out = append(out, r)
	}
	if len(out) > MaxName {
		out = out[:MaxName]
	}
	return strings.TrimSpace(string(out))
}

// ParseHeard reads advertising data: fields of a length, a type and that
// many bytes less one. A full name wins over a short one. A field that runs
// past the end ends the reading; what was read before it is kept.
func ParseHeard(data []byte) Heard {
	var h Heard
	full := false
	for len(data) >= 2 {
		n := int(data[0])
		if n == 0 || n > len(data)-1 {
			break
		}
		kind, value := data[1], data[2:1+n]
		switch {
		case kind == adFullName || (kind == adShortName && !full):
			h.Name, full = showable(value), full || kind == adFullName
		case kind == adAppearance && len(value) == 2:
			h.Appearance = binary.LittleEndian.Uint16(value)
		}
		data = data[1+n:]
	}
	return h
}

// Text writes an address as people do: highest byte first, colons between.
func (a Address) Text() string {
	const digits = "0123456789abcdef"
	out := make([]byte, 0, 17)
	for i := len(a) - 1; i >= 0; i-- {
		out = append(out, digits[a[i]>>4], digits[a[i]&0x0f])
		if i > 0 {
			out = append(out, ':')
		}
	}
	return string(out)
}

// LEStartEncryption is the parameters that turn a link's encryption on with
// a 128-bit key the two devices share: the connection, the key's name as
// the other device gave it (its 8 random bytes and its EDIV; both zero for
// the short-term key of a pairing in progress), and the key, lowest byte first.
func LEStartEncryption(handle uint16, rand [8]byte, ediv uint16, key [16]byte) []byte {
	p := binary.LittleEndian.AppendUint16(make([]byte, 0, 28), handle)
	p = append(p, rand[:]...)
	p = binary.LittleEndian.AppendUint16(p, ediv)
	return append(p, key[:]...)
}

// ParseEncryptionChange reads an Encryption Change event: whose link, the
// status it came with, and whether the link is now encrypted. False for any
// other event or one too short.
func ParseEncryptionChange(e Event) (handle uint16, status byte, on bool, ok bool) {
	p := e.Parameters
	if e.Code != EventEncryptionChange || len(p) < 4 {
		return 0, 0, false, false
	}
	return binary.LittleEndian.Uint16(p[1:]) & 0x0fff, p[0], p[3] != 0, true
}
