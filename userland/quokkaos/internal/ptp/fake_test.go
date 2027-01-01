package ptp

import (
	"encoding/binary"
	"unicode/utf16"
)

// fakeFile is a file or a folder of the simulated phone.
type fakeFile struct {
	handle, parent uint32
	name           string
	folder         bool
	data           []byte
}

// fakePhone is a Transport with a phone behind it: it answers the
// operations this package makes, as a device does, in transfers of at most
// `packet` bytes when that is set (to split data over several transfers).
type fakePhone struct {
	files    []fakeFile
	locked   bool
	open     bool
	out      [][]byte // transfers waiting to be taken
	chunk    int      // the most bytes a transfer carries; 0: all at once
	unknown  bool     // data blocks say 0xFFFFFFFF for their length
	zeroTail bool     // an empty transfer follows each data block
	commands []uint16
}

func ptpText(s string) []byte {
	if s == "" {
		return []byte{0}
	}
	units := append(utf16.Encode([]rune(s)), 0)
	out := []byte{byte(len(units))}
	for _, u := range units {
		out = binary.LittleEndian.AppendUint16(out, u)
	}
	return out
}

func array32(v []uint32) []byte {
	out := binary.LittleEndian.AppendUint32(nil, uint32(len(v)))
	for _, x := range v {
		out = binary.LittleEndian.AppendUint32(out, x)
	}
	return out
}

func (p *fakePhone) respond(id uint32, code uint16) {
	b := make([]byte, headerBytes)
	binary.LittleEndian.PutUint32(b, headerBytes)
	binary.LittleEndian.PutUint16(b[4:], kindResponse)
	binary.LittleEndian.PutUint16(b[6:], code)
	binary.LittleEndian.PutUint32(b[8:], id)
	p.out = append(p.out, b)
}

func (p *fakePhone) data(id uint32, code uint16, payload []byte) {
	b := make([]byte, headerBytes, headerBytes+len(payload))
	length := uint32(headerBytes + len(payload))
	if p.unknown {
		length = 0xFFFFFFFF
	}
	binary.LittleEndian.PutUint32(b, length)
	binary.LittleEndian.PutUint16(b[4:], kindData)
	binary.LittleEndian.PutUint16(b[6:], code)
	binary.LittleEndian.PutUint32(b[8:], id)
	b = append(b, payload...)
	step := p.chunk
	if step == 0 {
		step = len(b)
	}
	for at := 0; at < len(b); at += step {
		end := min(at+step, len(b))
		p.out = append(p.out, b[at:end])
	}
	if p.zeroTail || (p.unknown && len(b)%transferBytes == 0) {
		p.out = append(p.out, nil)
	}
	p.respond(id, respOK)
}

func (p *fakePhone) deviceInfo() []byte {
	b := []byte{100, 0, 6, 0, 0, 0, 100, 0}
	b = append(b, ptpText("microsoft.com: 1.0;")...)
	b = append(b, 0, 0)
	for i := 0; i < 5; i++ {
		b = append(b, 2, 0, 0, 0, 1, 0x10, 2, 0x10)
	}
	for _, s := range []string{"Maker", "Phone One", "1.0", "SERIAL1"} {
		b = append(b, ptpText(s)...)
	}
	return b
}

func (p *fakePhone) storageInfo() []byte {
	b := []byte{3, 0, 2, 0, 0, 0}
	b = binary.LittleEndian.AppendUint64(b, 64<<30)
	b = binary.LittleEndian.AppendUint64(b, 10<<30)
	b = binary.LittleEndian.AppendUint32(b, 0xFFFFFFFF)
	return append(append(b, ptpText("Internal shared storage")...), ptpText("")...)
}

func (p *fakePhone) objectInfo(f fakeFile) []byte {
	format := uint16(0x3801)
	if f.folder {
		format = FormatFolder
	}
	b := binary.LittleEndian.AppendUint32(nil, 0x00010001)
	b = binary.LittleEndian.AppendUint16(b, format)
	b = append(b, 0, 0)
	b = binary.LittleEndian.AppendUint32(b, uint32(len(f.data)))
	b = append(b, make([]byte, 26)...)
	b = binary.LittleEndian.AppendUint32(b, f.parent)
	b = append(b, make([]byte, 10)...)
	b = append(b, ptpText(f.name)...)
	b = append(b, ptpText("20261231T120000")...)
	b = append(b, ptpText("20261231T120500")...)
	return append(b, ptpText("")...)
}

func (p *fakePhone) file(handle uint32) (fakeFile, bool) {
	for _, f := range p.files {
		if f.handle == handle {
			return f, true
		}
	}
	return fakeFile{}, false
}

func (p *fakePhone) children(parent uint32) []uint32 {
	if parent == RootFolder {
		parent = 0
	}
	var out []uint32
	for _, f := range p.files {
		if f.parent == parent {
			out = append(out, f.handle)
		}
	}
	return out
}

// Send takes a command and queues what the phone answers.
func (p *fakePhone) Send(b []byte) error {
	code, id := binary.LittleEndian.Uint16(b[6:]), binary.LittleEndian.Uint32(b[8:])
	var params []uint32
	for at := headerBytes; at+4 <= len(b); at += 4 {
		params = append(params, binary.LittleEndian.Uint32(b[at:]))
	}
	p.commands = append(p.commands, code)
	p.answer(code, id, params)
	return nil
}

func (p *fakePhone) answer(code uint16, id uint32, params []uint32) {
	switch code {
	case opOpenSession:
		if p.open {
			p.respond(id, respSessionAlreadyOpen)
			return
		}
		p.open = true
		p.respond(id, respOK)
	case opCloseSession:
		p.open = false
		p.respond(id, respOK)
	case opGetDeviceInfo:
		p.data(id, code, p.deviceInfo())
	case opGetStorageIDs:
		if p.locked {
			p.data(id, code, array32(nil))
			return
		}
		p.data(id, code, array32([]uint32{0x00010001}))
	case opGetStorageInfo:
		p.data(id, code, p.storageInfo())
	case opGetObjectHandles:
		p.data(id, code, array32(p.children(params[2])))
	default:
		p.answerObject(code, id, params)
	}
}

func (p *fakePhone) answerObject(code uint16, id uint32, params []uint32) {
	f, found := p.file(params[0])
	switch {
	case !found:
		p.respond(id, 0x2009)
	case code == opGetObjectInfo:
		p.data(id, code, p.objectInfo(f))
	case code == opGetObject:
		p.data(id, code, f.data)
	default:
		p.respond(id, 0x2005)
	}
}

// Take gives the next queued transfer.
func (p *fakePhone) Take(max int) ([]byte, error) {
	if len(p.out) == 0 {
		return nil, ErrShort
	}
	b := p.out[0]
	if len(b) > max {
		p.out[0] = b[max:] // what one request did not take waits for the next
		return b[:max], nil
	}
	p.out = p.out[1:]
	return b, nil
}

// aPhone is a phone with DCIM/Camera holding two pictures, and a Music folder.
func aPhone() *fakePhone {
	big := make([]byte, 100_000)
	for i := range big {
		big[i] = byte(i * 7)
	}
	return &fakePhone{files: []fakeFile{
		{handle: 1, parent: 0, name: "DCIM", folder: true},
		{handle: 2, parent: 0, name: "Music", folder: true},
		{handle: 3, parent: 1, name: "Camera", folder: true},
		{handle: 4, parent: 3, name: "IMG_0001.JPG", data: []byte("a small picture")},
		{handle: 5, parent: 3, name: "IMG_0002.JPG", data: big},
	}}
}
