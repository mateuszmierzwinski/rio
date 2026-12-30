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
	OpDisconnect          Opcode = 0x0406
	OpSetEventMask        Opcode = 0x0c01
	OpReset               Opcode = 0x0c03
	OpReadLocalVersion    Opcode = 0x1001
	OpReadBufferSize      Opcode = 0x1005
	OpReadAddress         Opcode = 0x1009
	OpLESetEventMask      Opcode = 0x2001
	OpLEReadBufferSize    Opcode = 0x2002
	OpLESetScanParameters Opcode = 0x200b
	OpLESetScanEnable     Opcode = 0x200c
	OpLECreateConnection  Opcode = 0x200d
	OpLECancelConnection  Opcode = 0x200e
	OpLEStartEncryption   Opcode = 0x2019
)

// Event codes read so far.
const (
	EventInquiryComplete       byte = 0x01
	EventInquiryResult         byte = 0x02
	EventDisconnectionComplete byte = 0x05
	EventEncryptionChange      byte = 0x08
	EventCommandComplete       byte = 0x0e
	EventCommandStatus         byte = 0x0f
	EventCompletedPackets      byte = 0x13
	EventInquiryResultRSSI     byte = 0x22
	EventExtendedInquiryResult byte = 0x2f
	EventLEMeta                byte = 0x3e
)

// The low-energy events read so far, by the first byte of an LE Meta event.
const (
	SubeventConnectionComplete byte = 0x01
	SubeventAdvertisingReport  byte = 0x02 // what scanning heard
)

// MaxData is the most data one packet carries on any controller: what three
// radio slots hold. A controller says its own, smaller, limit when asked.
const MaxData = 1021

// ReasonUserEnded is the reason a host gives the Disconnect command when it
// ends a connection itself ("remote user terminated connection": the other
// side is told the user ended it). The command takes only a handful of
// reasons; the board's controller refused 0x16 with "invalid parameters".
const ReasonUserEnded byte = 0x13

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

// Connection is a link to another device, as the controller reports it once made.
type Connection struct {
	Handle      uint16
	Peer        Address
	PeerKind    byte   // 0 a public address, 1 a random one
	Interval    uint16 // in units of 1.25 ms
	Supervision uint16 // in units of 10 ms
}

// Data is one data packet: a piece of what a higher layer sends over a connection.
type Data struct {
	Handle  uint16
	First   bool // the piece begins a higher layer's frame; otherwise it goes on with one
	Payload []byte
}

// Completed says how many of the host's data packets a connection's link has let go of.
type Completed struct {
	Handle  uint16
	Packets uint16
}

// BufferSize is how much data a controller takes at a time on its low-energy links.
type BufferSize struct {
	PacketBytes uint16
	Packets     uint16
}

// The fields of advertising data read here (Assigned Numbers, "Common Data Types").
const (
	adShortName  byte = 0x08
	adFullName   byte = 0x09
	adAppearance byte = 0x19
)

// MaxName is the most of a device's name that is kept: what a status line shows.
const MaxName = 48

// Heard is what one advertisement says of its sender, for a list a person reads.
type Heard struct {
	Name       string // its name for itself, made safe to show; "" when it gave none
	Appearance uint16 // what kind of thing it says it is (0: not said); 0x03c1 a keyboard, 0x03c2 a mouse
}
