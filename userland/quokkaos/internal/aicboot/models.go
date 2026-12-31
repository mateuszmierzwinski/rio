// Package aicboot readies an AICSemi AIC8800 Wi-Fi adapter that waits for
// its firmware (USB a69c:8800): the messages its boot ROM takes, the
// maker's files cut into them, and the order they go in. Written from the
// facts of the maker's driver (plan K10.6; Matt, 2026-12-30: that driver
// may be read, nothing of it copied). The firmware itself is fetched to the
// board, never part of the repository.
package aicboot

// Message ids of the boot ROM's debug task; a request's confirmation is its id plus one.
const (
	MsgRead        uint16 = 0x0400
	MsgWrite       uint16 = 0x0402
	MsgBlockWrite  uint16 = 0x040B
	MsgStart       uint16 = 0x040D
	MsgMaskedWrite uint16 = 0x0411
)

const (
	debugTask uint16 = 1
	hostTask  uint16 = 100
	frameType byte   = 0x11
	headBytes        = 16 // before a message's parameters, both ways
	// BlockBytes is the data one block write carries.
	BlockBytes = 1024
	// StartAuto is the start request's way of starting: the firmware just loaded.
	StartAuto uint32 = 1
	// StartReboot sends a running chip back to its boot ROM: its radio is off until firmware is loaded again.
	StartReboot uint32 = 3
	// RebootDelay is what a reboot request carries where a start carries an address.
	RebootDelay uint32 = 2000
)

// Where the maker's files go in the chip's memory, and what its set-up reads and writes.
const (
	AddrFirmware    uint32 = 0x00110000
	AddrFunctions   uint32 = 0x00161928 // the Bluetooth part's table (fw_adid)
	AddrPatch       uint32 = 0x00100000 // the Bluetooth part's patch (fw_patch)
	AddrRevision    uint32 = 0x40500000
	AddrSubRevision uint32 = 0x00000004
	addrConfigBase  uint32 = AddrFirmware + 0x180
	addrConfigList  uint32 = 0x001E6000
	addrConfigWhere uint32 = 0x001E5318
	addrConfigCount uint32 = 0x001E531C
	addrRadio       uint32 = 0x40344058
	maskRadio       uint32 = 0x00800000
)

// Revisions of the chip, as its revision register says them.
const (
	RevisionU02 byte = 0x03
	RevisionU03 byte = 0x07
	subU04      byte = 0x20
)

// Silicon is which chip this is: bits 23..16 of the revision register and
// bits 11..4 of the word at address 4.
type Silicon struct {
	Revision, SubRevision byte
}

// Reply is one message from the chip: its id and its parameters.
type Reply struct {
	ID     uint16
	Params []byte
}

// StepKind is what one step of the set-up does.
type StepKind int

// The kinds of step.
const (
	StepWrite  StepKind = iota // one word written
	StepBlock                  // up to BlockBytes written
	StepMasked                 // the bits of Mask written
	StepPause                  // nothing sent for Millis
)

// Step is one step of the set-up, in the order they are done.
type Step struct {
	Kind         StepKind
	Addr, Value  uint32
	Mask, Millis uint32
	Data         []byte
}

// Pair is an address and the word to write there.
type Pair struct {
	Addr, Value uint32
}

// Patch table entry types.
const (
	EntryMode    uint32 = 3 // the Bluetooth part's settings: its values are the host's to give
	EntryPowerOn uint32 = 4 // a pause follows it
	EntryVersion uint32 = 6 // text, not pairs: nothing is written
)

// Entry is one named entry of a patch table file.
type Entry struct {
	Name  string
	Type  uint32
	Pairs []Pair
}

// Files are the maker's files for one chip, read whole.
type Files struct {
	Firmware, Functions, Patch, PatchTable []byte
}

// Names are those files' names for one revision of the chip.
type Names struct {
	Firmware, Functions, Patch, PatchTable string
}
