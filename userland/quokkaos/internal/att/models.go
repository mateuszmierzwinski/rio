// Package att is the attribute protocol (Bluetooth Core Specification, Vol 3
// Part F) as the units a client sends and the answers it reads: how a
// low-energy device's services and their values are found. Pure.
//
// Every answer is another device's word: counts and lengths are checked
// against what actually arrived.
package att

import "fmt"

// The units' first bytes.
const (
	OpError               byte = 0x01
	OpExchangeMTURequest  byte = 0x02
	OpExchangeMTUResponse byte = 0x03
	OpFindInfoRequest     byte = 0x04
	OpFindInfoResponse    byte = 0x05
	OpReadRequest         byte = 0x0a
	OpReadResponse        byte = 0x0b
	OpReadBlobRequest     byte = 0x0c // a read from an offset: for a value longer than one unit
	OpReadBlobResponse    byte = 0x0d
	OpReadByTypeRequest   byte = 0x08
	OpReadByTypeResponse  byte = 0x09
	OpReadByGroupRequest  byte = 0x10
	OpReadByGroupResponse byte = 0x11
	OpWriteRequest        byte = 0x12
	OpWriteResponse       byte = 0x13
	OpNotification        byte = 0x1b
	OpWriteCommand        byte = 0x52 // a write that is not answered
)

// DefaultMTU is the largest unit either side may send before a larger one is agreed.
const DefaultMTU = 23

// CodeNotSupported is what a device answers a request it has nothing to serve with.
const CodeNotSupported byte = 0x06

// CodeAttributeNotFound is how a server says a search found nothing more: the end of a discovery, not a failure.
const CodeAttributeNotFound byte = 0x0a

// The 16-bit names used here (Assigned Numbers).
const (
	TypePrimaryService  uint16 = 0x2800
	TypeDeviceName      uint16 = 0x2a00
	TypeCharacteristic  uint16 = 0x2803 // a characteristic's declaration
	ServiceHID          uint16 = 0x1812 // human interface device: a keyboard, a mouse
	NameProtocolMode    uint16 = 0x2a4e // 0 the boot protocol, 1 reports
	NameBootMouse       uint16 = 0x2a33 // the boot protocol's mouse report
	NameReportMap       uint16 = 0x2a4b // the device's own description of its reports
	NameReport          uint16 = 0x2a4d // one of its reports
	TypeReportReference uint16 = 0x2908 // a report's number and kind: 1 input, 2 output, 3 feature
	TypeNotifySwitch    uint16 = 0x2902 // the descriptor that turns a characteristic's notices on
)

// LastHandle is the highest handle an attribute can have.
const LastHandle uint16 = 0xffff

// UUID is a name of 2 or 16 bytes, in the order it travels (lowest byte first).
type UUID []byte

// String writes a short name as four hex digits and a long one in the usual
// grouped form, highest byte first.
func (u UUID) String() string {
	if len(u) == 2 {
		return fmt.Sprintf("%02x%02x", u[1], u[0])
	}
	if len(u) != 16 {
		return fmt.Sprintf("(%d bytes)", len(u))
	}
	return fmt.Sprintf("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
		u[15], u[14], u[13], u[12], u[11], u[10], u[9], u[8], u[7], u[6], u[5], u[4], u[3], u[2], u[1], u[0])
}

// Service is one primary service: the handles it spans and its name.
type Service struct {
	Start, End uint16
	Name       UUID
}

// Attribute is one attribute found by its type: where it is and what it holds.
type Attribute struct {
	Handle uint16
	Value  []byte
}

// Refusal is a server's error answer: which request it refuses, about which handle, and why.
type Refusal struct {
	Request byte
	Handle  uint16
	Code    byte
}

func (r Refusal) Error() string {
	return fmt.Sprintf("att: request %02x about handle %04x refused with code %02x", r.Request, r.Handle, r.Code)
}

// Characteristic is one characteristic as its declaration gives it: where
// the declaration is, what may be done with the value, where the value is,
// and its name.
type Characteristic struct {
	Declared   uint16
	Properties byte // bit 1 read, bit 3 write, bit 4 notify
	Value      uint16
	Name       UUID
}

// PropertyNotify is the bit of Properties that says the device can send the value unasked.
const PropertyNotify byte = 0x10

// Notice is a value a device sent unasked.
type Notice struct {
	Handle uint16
	Value  []byte
}

// Described is one attribute's handle and its type, as Find Information gives them.
type Described struct {
	Handle uint16
	Type   UUID
}
