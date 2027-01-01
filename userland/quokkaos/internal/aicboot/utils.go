package aicboot

import (
	"bytes"
	"encoding/binary"
)

var le = binary.LittleEndian

// Request is one message to the boot ROM as the bytes of one USB transfer:
// the length of what follows the first four bytes, the type, four zero
// bytes, the message's id, to and from, its parameters' length, and them.
func Request(id uint16, params []byte) []byte {
	out := make([]byte, headBytes+len(params))
	le.PutUint16(out[0:], uint16(len(out)-4)&0x0fff) // #nosec G115 -- the boot ROM's requests are a block at most: under 4 KiB, and masked to 12 bits
	out[2] = frameType
	le.PutUint16(out[8:], id)
	le.PutUint16(out[10:], debugTask)
	le.PutUint16(out[12:], hostTask)
	le.PutUint16(out[14:], uint16(len(params))) // #nosec G115 -- the boot ROM's requests are a block at most: under 4 KiB
	copy(out[headBytes:], params)
	return out
}

func words(v ...uint32) []byte {
	out := make([]byte, 4*len(v))
	for i, w := range v {
		le.PutUint32(out[4*i:], w)
	}
	return out
}

// ReadRequest asks for the word at addr.
func ReadRequest(addr uint32) []byte { return Request(MsgRead, words(addr)) }

// WriteRequest writes one word.
func WriteRequest(addr, value uint32) []byte { return Request(MsgWrite, words(addr, value)) }

// MaskedWriteRequest writes the bits of mask.
func MaskedWriteRequest(addr, mask, value uint32) []byte {
	return Request(MsgMaskedWrite, words(addr, mask, value))
}

// StartRequest starts what is at addr.
func StartRequest(addr, how uint32) []byte { return Request(MsgStart, words(addr, how)) }

// BlockWriteRequest writes up to BlockBytes of data at addr. The request is
// always a whole block long: what the data does not fill is zero.
func BlockWriteRequest(addr uint32, data []byte) ([]byte, error) {
	if len(data) > BlockBytes {
		return nil, ErrBlockTooLong
	}
	params := make([]byte, 8+BlockBytes)
	le.PutUint32(params[0:], addr)
	le.PutUint32(params[4:], uint32(len(data))) // #nosec G115 -- at most BlockBytes, checked above
	copy(params[8:], data)
	return Request(MsgBlockWrite, params), nil
}

// Replies are the messages in one transfer from the chip: units one after
// another, each a length, a type, the message and its parameters, up to the
// first with no length. Units that are not a command's answer are passed
// over, and one that says more than the transfer holds ends the reading.
func Replies(transfer []byte) []Reply {
	var out []Reply
	for at := 0; at+headBytes <= len(transfer); {
		unit := int(le.Uint16(transfer[at:]))
		if unit == 0 || at+4+unit > len(transfer) {
			break
		}
		n := int(le.Uint16(transfer[at+10:]))
		if transfer[at+2]&0x7f == frameType && unit >= headBytes-4+n {
			out = append(out, Reply{ID: le.Uint16(transfer[at+4:]), Params: bytes.Clone(transfer[at+headBytes : at+headBytes+n])})
		}
		at += (4 + unit + 3) &^ 3
	}
	return out
}

// SiliconFrom is the chip from its revision register and the word at address 4.
func SiliconFrom(revisionWord, subWord uint32) Silicon {
	return Silicon{Revision: byte(revisionWord >> 16), SubRevision: byte(subWord >> 4)} // #nosec G115 -- a field of the word shifted into a byte, its high bits not wanted
}

// NamesFor are the maker's file names for this chip.
func NamesFor(s Silicon) Names {
	if s.Revision == RevisionU03 {
		return Names{Firmware: "fmacfw.bin", Functions: "fw_adid_u03.bin", Patch: "fw_patch_u03.bin", PatchTable: "fw_patch_table_u03.bin"}
	}
	return Names{Firmware: "fmacfw.bin", Functions: "fw_adid.bin", Patch: "fw_patch.bin", PatchTable: "fw_patch_table.bin"}
}

func writes(pairs ...Pair) []Step {
	out := make([]Step, len(pairs))
	for i, p := range pairs {
		out[i] = Step{Kind: StepWrite, Addr: p.Addr, Value: p.Value}
	}
	return out
}

// RomFixName is the file a third-revision chip of sub-revision 0x20 wants
// besides the maker's own: a few words of the maker's code that go into
// its memory to mend its boot ROM. The words are in the maker's driver, not
// in a file of their own, so the script that fetches the firmware makes
// this file from there; they are not this repository's to carry.
const RomFixName = "rom_fix_u03_20.bin"

const addrRomFix uint32 = 0x0019B800

// NeedsRomFix says whether this chip wants RomFixName.
func NeedsRomFix(s Silicon) bool {
	return s.Revision == RevisionU03 && s.SubRevision == subU04
}

// romFixSteps are the four places in the ROM that are mended, the mending
// code written word by word, and the mending switched on.
func romFixSteps(fix []byte) ([]Step, error) {
	if len(fix) == 0 || len(fix)%4 != 0 || len(fix) > BlockBytes {
		return nil, ErrNoRomFix
	}
	out := writes(Pair{0x40040000, 0x0000042C}, Pair{0x40040004, 0x0000DD44}, Pair{0x40040008, 0x00000448}, Pair{0x4004000C, 0x0000044C})
	for at := 0; at < len(fix); at += 4 {
		out = append(out, Step{Kind: StepWrite, Addr: addrRomFix + uint32(at), Value: le.Uint32(fix[at:])})
	}
	return append(out, writes(Pair{0x40040084, addrRomFix}, Pair{0x40040080, 0x0000000F}, Pair{0x40100058, 0})...), nil
}

// RomFixRequests are the same mending as whole requests, for the running
// firmware: it wants it done again when it starts, in the same messages.
func RomFixRequests(fix []byte) ([][]byte, error) {
	steps, err := romFixSteps(fix)
	if err != nil {
		return nil, err
	}
	out := make([][]byte, len(steps))
	for i, s := range steps {
		out[i] = WriteRequest(s.Addr, s.Value)
	}
	return out, nil
}

// SystemSteps are the writes that ready the chip before any file goes: the
// ones its revision wants, then six every chip gets, the last of which
// stops the boot ROM's watchdog. romFix is RomFixName's bytes for a chip
// that needs them (NeedsRomFix), and is not looked at for any other.
func SystemSteps(s Silicon, romFix []byte) ([]Step, error) {
	var out []Step
	switch {
	case NeedsRomFix(s):
		fix, err := romFixSteps(romFix)
		if err != nil {
			return nil, err
		}
		out = fix
	case s.Revision == RevisionU02:
		out = writes(Pair{0x40040000, 0x00001AC8}, Pair{0x40040084, 0x00011580}, Pair{0x40040080, 0x00000001}, Pair{0x40100058, 0})
	}
	return append(out, writes(Pair{0x40500014, 0x00000101}, Pair{0x40500018, 0x0000010D}, Pair{0x40500004, 0x00000010},
		Pair{0x50000000, 0x03220204}, Pair{0x50019150, 0x00000002}, Pair{0x50017008, 0})...), nil
}

// ImageSteps are a file written at addr, a block at a time.
func ImageSteps(addr uint32, image []byte) ([]Step, error) {
	if len(image) == 0 {
		return nil, ErrEmptyFile
	}
	var out []Step
	for at := 0; at < len(image); at += BlockBytes {
		end := min(at+BlockBytes, len(image))
		out = append(out, Step{Kind: StepBlock, Addr: addr + uint32(at), Data: image[at:end]})
	}
	return out, nil
}

const (
	tableTag   = "AICBT_PT_TAG\x00"
	tagBytes   = 16
	entryHead  = 24
	noDataType = 1000 // an entry of this type or above has a head and nothing after it
)

// ParsePatchTable reads a patch table file: the maker's tag, then entries,
// each a name, a type, a count and that many pairs of address and word.
func ParsePatchTable(file []byte) ([]Entry, error) {
	if len(file) < tagBytes || string(file[:len(tableTag)]) != tableTag {
		return nil, ErrNotAPatchTable
	}
	var out []Entry
	for at := tagBytes; at < len(file); {
		if at+entryHead > len(file) {
			return nil, ErrNotAPatchTable
		}
		e := Entry{Name: string(bytes.TrimRight(file[at:at+16], "\x00")), Type: le.Uint32(file[at+16:])}
		n := int(le.Uint32(file[at+20:]))
		at += entryHead
		if e.Type >= noDataType {
			n = 0
		}
		if n < 0 || n > (len(file)-at)/8 {
			return nil, ErrNotAPatchTable
		}
		for i := range n {
			e.Pairs = append(e.Pairs, Pair{le.Uint32(file[at+8*i:]), le.Uint32(file[at+8*i+4:])})
		}
		out = append(out, e)
		at += 8 * n
	}
	return out, nil
}

// bluetoothSettings are the words a mode entry's first pairs are given:
// no hardware word, the working mode, Bluetooth alone without a switch,
// carried by the host's bus, a UART's speed and flow control (unused here),
// no low-power mode, and the transmit power's bounds.
var bluetoothSettings = [...]uint32{1, 0xFFFFFFFF, 0, 2, 1, 1500000, 1, 0, 0x00006020}

const powerOnPauseMillis = 100

// PatchSteps are a patch table's entries as writes, in the file's order: a
// mode entry's values are the host's settings, a power-on entry is followed
// by a pause, and a version entry writes nothing.
func PatchSteps(entries []Entry) []Step {
	var out []Step
	for _, e := range entries {
		if e.Type == EntryVersion {
			continue
		}
		for i, p := range e.Pairs {
			if e.Type == EntryMode && i < len(bluetoothSettings) {
				p.Value = bluetoothSettings[i]
			}
			out = append(out, Step{Kind: StepWrite, Addr: p.Addr, Value: p.Value})
		}
		if e.Type == EntryPowerOn {
			out = append(out, Step{Kind: StepPause, Millis: powerOnPauseMillis})
		}
	}
	return out
}

// settings are the Wi-Fi firmware's own, each an offset into its
// configuration and the word there: who the host is, where its buffers
// are, how much it gathers each way, and the message endpoint in use.
var settings = [...]Pair{
	{0x0044, 0x00000002}, {0x0048, 0x00000060}, {0x004C, 0x00040050}, {0x0050, 0x00000000}, {0x0054, 0x00190000},
	{0x0058, 0x00190140}, {0x005C, 0x00000EE0}, {0x0060, 0x00191020}, {0x0064, 0x0002EFE0}, {0x0068, 0x00000008},
	{0x006C, 0x00000040}, {0x0070, 0x00000040}, {0x0074, 0x00000020}, {0x0078, 0x00000000}, {0x007C, 0x00000020},
	{0x0080, 0x001D0000}, {0x0084, 0x0000FC00}, {0x0088, 0x001DFC00}, {0x00A8, 0x8D080103}, {0x00D0, 0x00010103},
	{0x00D4, 0x0404087C}, {0x00D8, 0x001C0000}, {0x00DC, 0x00008000}, {0x00E0, 0x04020A08}, {0x00E4, 0x00000001},
	{0x00FC, 0x00000302}, {0x0100, 0x0000000F},
}

// ConfigBaseAddr is where the loaded firmware says where its configuration is.
const ConfigBaseAddr = addrConfigBase

// ConfigSteps are the firmware's settings written as a list it reads when it
// starts (where the list is, how many words, then each setting's address and
// word), and the radio's bit cleared. base is the word read at ConfigBaseAddr.
func ConfigSteps(base uint32) []Step {
	out := writes(Pair{addrConfigWhere, addrConfigList}, Pair{addrConfigCount, uint32(2 * len(settings))})
	for i, s := range settings {
		at := addrConfigList + uint32(8*i)
		out = append(out, writes(Pair{at, base + s.Addr}, Pair{at + 4, s.Value})...)
	}
	return append(out, Step{Kind: StepMasked, Addr: addrRadio, Mask: maskRadio})
}

// StepRequest is a step as the message that does it; nil for a pause.
func StepRequest(s Step) ([]byte, error) {
	switch s.Kind {
	case StepWrite:
		return WriteRequest(s.Addr, s.Value), nil
	case StepMasked:
		return MaskedWriteRequest(s.Addr, s.Mask, s.Value), nil
	case StepBlock:
		return BlockWriteRequest(s.Addr, s.Data)
	default:
		return nil, nil
	}
}
