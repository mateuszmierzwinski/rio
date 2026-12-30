package rtlbt

import (
	"bytes"
	"encoding/binary"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

const (
	headerBytes   = 14 // the signature, the version, the count
	perPatchBytes = 8  // a chip number, a length, an offset
	versionBytes  = 4
)

var (
	signature = []byte("Realtech")
	ending    = []byte{0x51, 0x04, 0xfd, 0x77}
	chips     = []Chip{
		{Name: "RTL8761B", LMPSubversion: 0x8761, HCIRevision: 0x000b, Project: 14,
			PatchFile: "rtl_bt/rtl8761bu_fw.bin", ConfigFile: "rtl_bt/rtl8761bu_config.bin"},
	}
)

// ChipFor is the chip a controller in its ROM state is, by what it reports
// of itself; false for a controller that is not Realtek's, is not known, or
// already runs a patch (its subversion is then the patch's, not the chip's).
func ChipFor(v hci.LocalVersion) (Chip, bool) {
	for _, c := range chips {
		if v.Manufacturer == Manufacturer && v.LMPSubversion == c.LMPSubversion && v.HCIRevision == c.HCIRevision {
			return c, true
		}
	}
	return Chip{}, false
}

// ProjectOf is the project a patch file says it is for, found by reading
// its instructions backwards from the ending.
func ProjectOf(file []byte) (byte, error) {
	if len(file) < headerBytes+len(ending)+3 || !bytes.HasPrefix(file, signature) || !bytes.HasSuffix(file, ending) {
		return 0, ErrNotAPatchFile
	}
	for at := len(file) - len(ending); at >= headerBytes+3; {
		kind, length, data := file[at-1], file[at-2], file[at-3]
		switch {
		case kind == 0xff || length == 0:
			return 0, ErrNotAPatchFile
		case kind == 0 && length == 1:
			return data, nil
		}
		at -= 3 + int(length)
	}
	return 0, ErrNotAPatchFile
}

// SelectPatch is the patch in `file` for a controller whose ROM is version
// `rom`: the one numbered rom+1, with the file's version written over its
// last four bytes. Every offset and length is the file's word and is checked
// against the file's real size.
func SelectPatch(file []byte, rom byte) (Patch, error) {
	if len(file) < headerBytes || !bytes.HasPrefix(file, signature) {
		return Patch{}, ErrNotAPatchFile
	}
	version := binary.LittleEndian.Uint32(file[8:])
	count := int(binary.LittleEndian.Uint16(file[12:]))
	if len(file) < headerBytes+perPatchBytes*count {
		return Patch{}, ErrNotAPatchFile
	}
	ids, lengths, offsets := file[headerBytes:], file[headerBytes+2*count:], file[headerBytes+4*count:]
	for i := range count {
		if binary.LittleEndian.Uint16(ids[2*i:]) != uint16(rom)+1 {
			continue
		}
		return cutPatch(file, binary.LittleEndian.Uint32(offsets[4*i:]), binary.LittleEndian.Uint16(lengths[2*i:]), version)
	}
	return Patch{}, ErrNoPatch
}

// cutPatch copies `length` bytes at `offset` out of the file and ends them with the version.
func cutPatch(file []byte, offset uint32, length uint16, version uint32) (Patch, error) {
	if length < versionBytes || uint64(offset)+uint64(length) > uint64(len(file)) || offset < headerBytes {
		return Patch{}, ErrNotAPatchFile
	}
	body := bytes.Clone(file[offset : offset+uint32(length)])
	binary.LittleEndian.PutUint32(body[len(body)-versionBytes:], version)
	return Patch{Version: version, Body: body}, nil
}

// Fragments cuts what is to be sent into the download commands' parameters:
// each a counter byte and up to FragmentBytes of data. The counter runs 0 to
// 0x7f and then from 1 again; the last has its top bit set. There is always
// a last one, empty when the data ends on a piece's edge.
func Fragments(data []byte) [][]byte {
	count := len(data)/FragmentBytes + 1
	out := make([][]byte, 0, count)
	counter := byte(0)
	for i := range count {
		piece := data[i*FragmentBytes : min((i+1)*FragmentBytes, len(data))]
		lead := counter
		if i == count-1 {
			lead |= 0x80
		}
		out = append(out, append([]byte{lead}, piece...))
		if counter++; counter > 0x7f {
			counter = 1
		}
	}
	return out
}
