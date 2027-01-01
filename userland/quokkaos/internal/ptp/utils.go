package ptp

import (
	"encoding/binary"
	"unicode/utf16"
)

// responseNames names the response codes a person is likely to meet.
var responseNames = map[uint16]string{
	0x2001: "OK", 0x2002: "general error", 0x2003: "session not open", 0x2005: "operation not supported",
	0x2008: "invalid storage", 0x2009: "invalid object handle", 0x200F: "access denied", 0x2013: "store not available",
	0x2019: "device busy", 0x201D: "invalid parameter", 0x201E: "session already open",
}

// responseName gives a response code's name, or "unknown".
func responseName(code uint16) string {
	if name, known := responseNames[code]; known {
		return name
	}
	return "unknown"
}

// encodeCommand builds a command container.
func encodeCommand(code uint16, id uint32, params ...uint32) []byte {
	out := make([]byte, headerBytes+4*len(params))
	binary.LittleEndian.PutUint32(out[0:], uint32(len(out))) // #nosec G115 -- a header and a handful of parameters
	binary.LittleEndian.PutUint16(out[4:], kindCommand)
	binary.LittleEndian.PutUint16(out[6:], code)
	binary.LittleEndian.PutUint32(out[8:], id)
	for i, p := range params {
		binary.LittleEndian.PutUint32(out[headerBytes+4*i:], p)
	}
	return out
}

// decodeHeader reads a container's header from the start of a transfer.
func decodeHeader(b []byte) (container, error) {
	if len(b) < headerBytes {
		return container{}, ErrShort
	}
	c := container{
		Length: binary.LittleEndian.Uint32(b[0:]),
		Kind:   binary.LittleEndian.Uint16(b[4:]),
		Code:   binary.LittleEndian.Uint16(b[6:]),
		ID:     binary.LittleEndian.Uint32(b[8:]),
	}
	if c.Length < headerBytes {
		return container{}, ErrMalformed
	}
	return c, nil
}

// decodeResponse reads a whole response container: at most five parameters.
func decodeResponse(b []byte) (container, error) {
	c, err := decodeHeader(b)
	if err != nil {
		return container{}, err
	}
	if c.Kind != kindResponse || int(c.Length) > len(b) || (c.Length-headerBytes)%4 != 0 || c.Length > headerBytes+20 {
		return container{}, ErrMalformed
	}
	for at := headerBytes; at < int(c.Length); at += 4 {
		c.Params = append(c.Params, binary.LittleEndian.Uint32(b[at:]))
	}
	return c, nil
}

// reader walks a dataset; the first read past its end sets short and every
// later read answers zero.
type reader struct {
	b     []byte
	short bool
}

func (r *reader) take(n int) []byte {
	if r.short || n > len(r.b) {
		r.short = true
		return nil
	}
	out := r.b[:n]
	r.b = r.b[n:]
	return out
}

func (r *reader) u8() uint8 {
	if b := r.take(1); b != nil {
		return b[0]
	}
	return 0
}

func (r *reader) u16() uint16 {
	if b := r.take(2); b != nil {
		return binary.LittleEndian.Uint16(b)
	}
	return 0
}

func (r *reader) u32() uint32 {
	if b := r.take(4); b != nil {
		return binary.LittleEndian.Uint32(b)
	}
	return 0
}

func (r *reader) u64() uint64 {
	if b := r.take(8); b != nil {
		return binary.LittleEndian.Uint64(b)
	}
	return 0
}

// text reads a PTP string: a count of UTF-16 units, then the units, the
// last of them a zero.
func (r *reader) text() string {
	n := int(r.u8())
	raw := r.take(2 * n)
	if raw == nil || n == 0 {
		return ""
	}
	units := make([]uint16, 0, n)
	for i := 0; i < n; i++ {
		u := binary.LittleEndian.Uint16(raw[2*i:])
		if u == 0 {
			break
		}
		units = append(units, u)
	}
	return string(utf16.Decode(units))
}

// skipArray passes over an array of 16-bit values.
func (r *reader) skipArray16() {
	n := r.u32()
	if uint64(n)*2 > uint64(len(r.b)) {
		r.short = true
		return
	}
	r.take(int(n) * 2)
}

// done gives ErrShort when any read ran past the end.
func (r *reader) done() error {
	if r.short {
		return ErrShort
	}
	return nil
}

// decodeDeviceInfo reads a DeviceInfo dataset.
func decodeDeviceInfo(b []byte) (DeviceInfo, error) {
	r := &reader{b: b}
	r.u16() // standard version
	r.u32() // vendor extension id
	r.u16() // vendor extension version
	info := DeviceInfo{Extension: r.text()}
	r.u16() // functional mode
	for i := 0; i < 5; i++ {
		r.skipArray16() // operations, events, properties, capture formats, image formats
	}
	info.Manufacturer, info.Model, info.Version, info.Serial = r.text(), r.text(), r.text(), r.text()
	return info, r.done()
}

// decodeStorageInfo reads a StorageInfo dataset.
func decodeStorageInfo(id uint32, b []byte) (Storage, error) {
	r := &reader{b: b}
	r.u16() // storage type
	r.u16() // filesystem type
	r.u16() // access capability
	s := Storage{ID: id, Capacity: r.u64(), Free: r.u64()}
	r.u32() // free space in objects
	s.Description, s.Label = r.text(), r.text()
	return s, r.done()
}

// decodeObjectInfo reads an ObjectInfo dataset.
func decodeObjectInfo(handle uint32, b []byte) (Object, error) {
	r := &reader{b: b}
	o := Object{Handle: handle, Storage: r.u32(), Format: r.u16()}
	r.u16() // protection
	o.Size = r.u32()
	r.take(26) // the thumbnail's and the picture's measures
	o.Parent = r.u32()
	r.take(10) // association type and description, sequence number
	o.Name = r.text()
	r.text() // created
	o.Modified = r.text()
	return o, r.done()
}

// decodeHandles reads an array of 32-bit values (storage ids, object handles).
func decodeHandles(b []byte) ([]uint32, error) {
	r := &reader{b: b}
	n := r.u32()
	if n > maxHandles {
		return nil, ErrTooMany
	}
	if uint64(n)*4 > uint64(len(r.b)) {
		return nil, ErrShort
	}
	out := make([]uint32, n)
	for i := range out {
		out[i] = r.u32()
	}
	return out, nil
}

// SafeName gives a device's file name as one that can be made in a folder
// here: no separator, no "." or "..", nothing that is not printable.
func SafeName(name string) string {
	out := make([]rune, 0, len(name))
	for _, c := range name {
		if c == '/' || c == '\\' || c < 0x20 || c == 0x7f {
			c = '_'
		}
		out = append(out, c)
	}
	if len(out) > maxText {
		out = out[:maxText]
	}
	if s := string(out); s != "" && s != "." && s != ".." {
		return s
	}
	return "_"
}
