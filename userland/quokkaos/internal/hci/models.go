// Package hci is the Bluetooth host controller interface as packets: the
// commands a host sends and the events a controller answers with (Bluetooth
// Core Specification, Vol 4 Part E). Pure: who carries the packets is the
// caller's business (cmd/bluetoothd reads and writes /dev/bluetooth).
//
// Every event is the controller's, and a controller is whatever was plugged
// in, so each reader checks lengths before it believes them.
package hci

// The kinds of packet, by the byte that leads each one on /dev/bluetooth
// (the numbers of the specification's UART transport, Vol 4 Part A).
const (
	KindCommand byte = 1
	KindData    byte = 2
	KindEvent   byte = 4
)

// Opcode names a command: its group in the top six bits, the command in the rest.
type Opcode uint16

// The commands this stack sends so far.
const (
	OpInquiry             Opcode = 0x0401
	OpSetEventMask        Opcode = 0x0c01
	OpReset               Opcode = 0x0c03
	OpReadLocalVersion    Opcode = 0x1001
	OpReadBufferSize      Opcode = 0x1005
	OpReadAddress         Opcode = 0x1009
	OpLESetEventMask      Opcode = 0x2001
	OpLEReadBufferSize    Opcode = 0x2002
	OpLESetScanParameters Opcode = 0x200b
	OpLESetScanEnable     Opcode = 0x200c
)

// Event codes read so far.
const (
	EventInquiryComplete       byte = 0x01
	EventInquiryResult         byte = 0x02
	EventCommandComplete       byte = 0x0e
	EventCommandStatus         byte = 0x0f
	EventInquiryResultRSSI     byte = 0x22
	EventExtendedInquiryResult byte = 0x2f
	EventLEMeta                byte = 0x3e
)

// SubeventAdvertisingReport is the low-energy event that carries what scanning heard.
const SubeventAdvertisingReport byte = 0x02

// MaxParameters is the most a command or an event carries: its length is one byte.
const MaxParameters = 255

// Event is one event as it came: its code and its parameters.
type Event struct {
	Code       byte
	Parameters []byte
}

// Answer is what a controller says to one command: a Command Complete with
// what the command returns, or a Command Status for one that goes on in the
// background (Return is then empty).
type Answer struct {
	Opcode Opcode
	Status byte
	Return []byte
}

// LocalVersion is what Read Local Version Information returns.
type LocalVersion struct {
	HCIVersion    byte
	HCIRevision   uint16
	LMPVersion    byte
	Manufacturer  uint16
	LMPSubversion uint16
}

// Address is a device's 48-bit address, in the order it travels: lowest byte first.
type Address [6]byte

// Advertisement is one low-energy advertising report.
type Advertisement struct {
	Kind        byte
	AddressKind byte
	Address     Address
	Data        []byte
	RSSI        int8
}
