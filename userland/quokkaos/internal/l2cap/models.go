// Package l2cap is the framing every higher Bluetooth protocol travels in
// (Bluetooth Core Specification, Vol 3 Part A): a frame is a length, a
// channel number and that many bytes, and it crosses a connection cut into
// the pieces the controller takes. Pure.
//
// What comes off a connection is another device's word, so an Assembler
// believes no length it has not bounded.
package l2cap

// The channels every low-energy connection has from the start.
const (
	ChannelAttribute uint16 = 0x0004 // the attribute protocol
	ChannelSignal    uint16 = 0x0005 // low-energy signalling
	ChannelSecurity  uint16 = 0x0006 // the security manager
)

// HeaderBytes is a frame's length and channel.
const HeaderBytes = 4

// MaxFrame bounds what an Assembler will put together: far more than the
// attribute protocol's largest unit (517 bytes) and far less than the 64 KiB
// a frame's length field could claim.
const MaxFrame = 4096

// Frame is one whole frame as it arrived.
type Frame struct {
	Channel uint16
	Payload []byte
}

// Assembler puts one connection's incoming pieces back into frames.
type Assembler struct {
	buf  []byte
	want int // the whole frame's bytes, header included; 0 while none is begun
}
