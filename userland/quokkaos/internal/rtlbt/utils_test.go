package rtlbt

import (
	"bytes"
	"encoding/binary"
	"errors"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// patchFile makes a file in the maker's layout with two patches (for ROM
// versions 0 and 1) of the given lengths, each filled with its own byte, and
// instructions that name `project`.
func patchFile(project byte, lengths ...uint16) []byte {
	f := append([]byte("Realtech"), 0x22, 0xd9, 0xc6, 0xdf)
	f = binary.LittleEndian.AppendUint16(f, uint16(len(lengths)))
	for i := range lengths {
		f = binary.LittleEndian.AppendUint16(f, uint16(i+1))
	}
	for _, n := range lengths {
		f = binary.LittleEndian.AppendUint16(f, n)
	}
	offset := uint32(len(f) + 4*len(lengths))
	for _, n := range lengths {
		f = binary.LittleEndian.AppendUint32(f, offset)
		offset += uint32(n)
	}
	for i, n := range lengths {
		f = append(f, bytes.Repeat([]byte{byte(0xa0 + i)}, int(n))...)
	}
	f = append(f, 0, 0, 0, 0, 0xff, project, 1, 0)
	return append(f, 0x51, 0x04, 0xfd, 0x77)
}

func TestChipFor(t *testing.T) {
	rom := hci.LocalVersion{HCIVersion: 10, HCIRevision: 0x000b, LMPVersion: 10, Manufacturer: 0x005d, LMPSubversion: 0x8761}
	c, ok := ChipFor(rom)
	if !ok || c.Name != "RTL8761B" || c.Project != 14 {
		t.Fatalf("%+v %v", c, ok)
	}
	patched := rom
	patched.LMPSubversion, patched.HCIRevision = 0xd922, 0xdfc6
	if _, ok = ChipFor(patched); ok {
		t.Error("a patched controller was taken for one in its ROM state")
	}
	other := rom
	other.Manufacturer = 0x000a
	if _, ok = ChipFor(other); ok {
		t.Error("another maker's controller was taken for Realtek's")
	}
}

func TestProjectOf(t *testing.T) {
	if p, err := ProjectOf(patchFile(14, 40, 60)); err != nil || p != 14 {
		t.Fatalf("%d, %v", p, err)
	}
	f := patchFile(14, 40)
	for name, bad := range map[string][]byte{
		"empty":          nil,
		"no signature":   append([]byte("Realtexx"), f[8:]...),
		"no ending":      f[:len(f)-1],
		"only the frame": append([]byte("Realtech"), 0x51, 0x04, 0xfd, 0x77),
	} {
		if _, err := ProjectOf(bad); !errors.Is(err, ErrNotAPatchFile) {
			t.Errorf("%s: %v", name, err)
		}
	}
	f[len(f)-5] = 0xff // the instruction before the ending says the instructions end
	if _, err := ProjectOf(f); !errors.Is(err, ErrNotAPatchFile) {
		t.Errorf("no project instruction: %v", err)
	}
}

func TestSelectPatch(t *testing.T) {
	f := patchFile(14, 40, 60)
	p, err := SelectPatch(f, 1)
	if err != nil || len(p.Body) != 60 || p.Version != 0xdfc6d922 {
		t.Fatalf("%d bytes, version %08x, %v", len(p.Body), p.Version, err)
	}
	if p.Body[0] != 0xa1 || p.Body[55] != 0xa1 || !bytes.Equal(p.Body[56:], []byte{0x22, 0xd9, 0xc6, 0xdf}) {
		t.Errorf("the second patch with the version at its end: % x", p.Body[50:])
	}
	if f[len(f)-20] == 0x22 {
		t.Error("the file itself was written to")
	}
	if _, err = SelectPatch(f, 2); !errors.Is(err, ErrNoPatch) {
		t.Errorf("ROM version 2: %v", err)
	}
	if _, err = SelectPatch(f, 255); !errors.Is(err, ErrNoPatch) {
		t.Errorf("ROM version 255: %v", err)
	}
}

func TestSelectPatchFromAFileThatLies(t *testing.T) {
	for name, damage := range map[string]func(f []byte){
		"an offset past the end":    func(f []byte) { binary.LittleEndian.PutUint32(f[22:], 0xfffffff0) },
		"an offset inside the head": func(f []byte) { binary.LittleEndian.PutUint32(f[22:], 4) },
		"a length past the end":     func(f []byte) { binary.LittleEndian.PutUint16(f[18:], 60000) },
		"a length under a version":  func(f []byte) { binary.LittleEndian.PutUint16(f[18:], 3) },
		"more patches than bytes":   func(f []byte) { binary.LittleEndian.PutUint16(f[12:], 60000) },
	} {
		f := patchFile(14, 40, 60)
		damage(f)
		if _, err := SelectPatch(f, 0); !errors.Is(err, ErrNotAPatchFile) {
			t.Errorf("%s: %v", name, err)
		}
	}
	if _, err := SelectPatch([]byte("Realtech"), 0); !errors.Is(err, ErrNotAPatchFile) {
		t.Errorf("a head cut short: %v", err)
	}
}

func TestFragments(t *testing.T) {
	data := make([]byte, 2*FragmentBytes+10)
	for i := range data {
		data[i] = byte(i)
	}
	got := Fragments(data)
	if len(got) != 3 || got[0][0] != 0 || got[1][0] != 1 || got[2][0] != 0x82 {
		t.Fatalf("%d pieces led by %x %x %x", len(got), got[0][0], got[1][0], got[2][0])
	}
	if len(got[0]) != 1+FragmentBytes || len(got[2]) != 11 || !bytes.Equal(got[1][1:], data[FragmentBytes:2*FragmentBytes]) {
		t.Errorf("lengths %d %d %d", len(got[0]), len(got[1]), len(got[2]))
	}
	if got = Fragments(data[:FragmentBytes]); len(got) != 2 || len(got[1]) != 1 || got[1][0] != 0x81 {
		t.Errorf("data that ends on an edge: %d pieces, the last % x", len(got), got[len(got)-1])
	}
	if got = Fragments(nil); len(got) != 1 || !bytes.Equal(got[0], []byte{0x80}) {
		t.Errorf("no data: % x", got)
	}
}

func TestFragmentsCounterGoesRound(t *testing.T) {
	got := Fragments(make([]byte, 130*FragmentBytes+1))
	if len(got) != 131 || got[127][0] != 0x7f || got[128][0] != 1 || got[129][0] != 2 || got[130][0] != 0x83 {
		t.Errorf("%d pieces; 127: %x, 128: %x, 129: %x, last: %x", len(got), got[127][0], got[128][0], got[129][0], got[130][0])
	}
}

func BenchmarkChipFor(b *testing.B) {
	v := hci.LocalVersion{HCIRevision: 0x000b, Manufacturer: 0x005d, LMPSubversion: 0x8761}
	for b.Loop() {
		_, _ = ChipFor(v)
	}
}

func BenchmarkProjectOf(b *testing.B) {
	f := patchFile(14, 14048, 30204)
	for b.Loop() {
		_, _ = ProjectOf(f)
	}
}

func BenchmarkSelectPatch(b *testing.B) {
	f := patchFile(14, 14048, 30204)
	for b.Loop() {
		_, _ = SelectPatch(f, 1)
	}
}

func BenchmarkFragments(b *testing.B) {
	data := make([]byte, 30210)
	for b.Loop() {
		_ = Fragments(data)
	}
}
