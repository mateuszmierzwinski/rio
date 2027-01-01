package ptp

import (
	"bytes"
	"encoding/binary"
	"errors"
	"testing"
)

// hostile is a Transport that answers every command with the transfers it
// was given: a device that lies.
type hostile struct{ out [][]byte }

func (h *hostile) Send([]byte) error { return nil }

func (h *hostile) Take(int) ([]byte, error) {
	if len(h.out) == 0 {
		return nil, ErrShort
	}
	b := h.out[0]
	h.out = h.out[1:]
	return b, nil
}

func header(length uint32, kind, code uint16, id uint32) []byte {
	b := make([]byte, headerBytes)
	binary.LittleEndian.PutUint32(b, length)
	binary.LittleEndian.PutUint16(b[4:], kind)
	binary.LittleEndian.PutUint16(b[6:], code)
	binary.LittleEndian.PutUint32(b[8:], id)
	return b
}

// A device that says it has four thousand million handles is refused
// before anything is set aside for them (resource exhaustion).
func TestCVEAHandleCountThatLies(t *testing.T) {
	payload := []byte{0xff, 0xff, 0xff, 0xff}
	d := NewDevice(&hostile{out: [][]byte{append(header(16, kindData, opGetObjectHandles, 0), payload...), header(12, kindResponse, respOK, 0)}})
	if _, err := d.Children(1, RootFolder); !errors.Is(err, ErrTooMany) {
		t.Fatalf("a count of 2^32-1: %v", err)
	}
	payload = []byte{0x10, 0x27, 0, 0} // ten thousand said, none sent
	d = NewDevice(&hostile{out: [][]byte{append(header(16, kindData, opGetObjectHandles, 0), payload...), header(12, kindResponse, respOK, 0)}})
	if _, err := d.Children(1, RootFolder); !errors.Is(err, ErrShort) {
		t.Fatalf("a count with nothing behind it: %v", err)
	}
}

// A dataset is never held past its limit, whatever length the device says
// and however long it goes on sending.
func TestCVEADatasetWithoutEnd(t *testing.T) {
	flood := [][]byte{append(header(0xFFFFFFFF, kindData, opGetDeviceInfo, 1), make([]byte, transferBytes-headerBytes)...)}
	for i := 0; i < 64; i++ {
		flood = append(flood, make([]byte, transferBytes))
	}
	d := &session{link: &hostile{out: flood}, next: 1}
	if _, err := d.dataset(opGetDeviceInfo); !errors.Is(err, ErrTooMany) {
		t.Fatalf("an endless dataset: %v", err)
	}
}

// A file's data never runs past the length its container gave.
func TestCVEMoreDataThanSaid(t *testing.T) {
	first := append(header(headerBytes+4, kindData, opGetObject, 0), []byte("abcdEXTRA-BYTES")...)
	d := NewDevice(&hostile{out: [][]byte{first, header(12, kindResponse, respOK, 0)}})
	var got bytes.Buffer
	if n, err := d.Fetch(1, &got); err != nil || n != 4 || got.String() != "abcd" {
		t.Fatalf("got %q (%d), %v", got.String(), n, err)
	}
}

// Containers that are cut short, say a length under their own header, or
// are of the wrong kind are errors, never a panic.
func TestCVEContainersThatAreWrong(t *testing.T) {
	for name, transfers := range map[string][][]byte{
		"seven bytes":              {{1, 2, 3, 4, 5, 6, 7}},
		"a length of three":        {header(3, kindResponse, respOK, 0)},
		"a command as an answer":   {header(12, kindCommand, opGetObject, 0)},
		"a response cut short":     {header(32, kindResponse, respOK, 0)},
		"another request's answer": {header(12, kindResponse, respOK, 9)},
		"data and then silence":    {append(header(100, kindData, opGetObject, 0), 1, 2, 3)},
		"nothing at all":           {},
	} {
		if _, err := NewDevice(&hostile{out: transfers}).Fetch(1, &bytes.Buffer{}); err == nil {
			t.Errorf("%s: taken as good", name)
		}
	}
}

// Datasets cut anywhere are ErrShort, and strings never read past them.
func TestCVEDatasetsCutAnywhere(t *testing.T) {
	phone := aPhone()
	whole := phone.objectInfo(phone.files[3])
	for cut := 0; cut < len(whole)-1; cut++ {
		if _, err := decodeObjectInfo(4, whole[:cut]); cut < 52 && !errors.Is(err, ErrShort) {
			t.Fatalf("an object info of %d bytes: %v", cut, err)
		}
	}
	info := phone.deviceInfo()
	for cut := 0; cut < len(info); cut++ {
		if _, err := decodeDeviceInfo(info[:cut]); !errors.Is(err, ErrShort) {
			t.Fatalf("a device info of %d bytes: %v", cut, err)
		}
	}
	if _, err := decodeDeviceInfo(append([]byte{100, 0, 6, 0, 0, 0, 100, 0, 0, 0, 0}, 0xff, 0xff, 0xff, 0x7f)); !errors.Is(err, ErrShort) {
		t.Fatalf("an array of two thousand million: %v", err)
	}
}
