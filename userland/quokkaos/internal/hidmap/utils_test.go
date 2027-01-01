package hidmap

import (
	"errors"
	"testing"
)

// A plain mouse: three buttons, five bits of padding, X, Y and a wheel of eight bits each, no report id.
var plain = []byte{
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x09, 0x01, 0xa1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
	0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
	0xc0, 0xc0,
}

// A mouse of the kind sold for Bluetooth: a keyboard-like report 1 first, then report 2 with sixteen
// buttons, X and Y of twelve bits, a wheel of eight, and a sideways wheel of another page.
var twelveBit = []byte{
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xc0,
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xa1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x95, 0x10, 0x75, 0x01, 0x81, 0x02,
	0x05, 0x01, 0x16, 0x01, 0xf8, 0x26, 0xff, 0x07, 0x75, 0x0c, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x06,
	0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06,
	0x05, 0x0c, 0x0a, 0x38, 0x02, 0x95, 0x01, 0x81, 0x06,
	0xc0, 0xc0,
}

func TestAPlainMouseIsFoundAndItsReportsRead(t *testing.T) {
	m, err := FindMouse(plain)
	if err != nil {
		t.Fatal(err)
	}
	if m.ReportID != 0 || m.Buttons != (Field{Bit: 0, Bits: 3}) || m.X != (Field{8, 8, true}) || m.Y != (Field{16, 8, true}) || m.Wheel != (Field{24, 8, true}) || m.Bytes != 4 {
		t.Fatalf("%+v", m)
	}
	motion, ok := m.Read([]byte{0x05, 0xfe, 0x03, 0xff})
	if !ok || motion != (Motion{Buttons: 5, DX: -2, DY: 3, Wheel: -1}) {
		t.Fatalf("%+v %v", motion, ok)
	}
	if _, ok := m.Read([]byte{1, 2, 3}); ok {
		t.Fatal("a report cut short was read")
	}
}

func TestAMouseWithTwelveBitAxesInItsSecondReportIsFound(t *testing.T) {
	m, err := FindMouse(twelveBit)
	if err != nil {
		t.Fatal(err)
	}
	if m.ReportID != 2 || m.Buttons != (Field{0, 16, false}) || m.X != (Field{16, 12, true}) || m.Y != (Field{28, 12, true}) || m.Wheel != (Field{40, 8, true}) || m.Bytes != 7 {
		t.Fatalf("%+v", m)
	}
	// left and middle held, x = -3 (0xffd), y = 5, wheel 1
	motion, ok := m.Read([]byte{0x05, 0x00, 0xfd, 0x5f, 0x00, 0x01, 0x00})
	if !ok || motion != (Motion{Buttons: 5, DX: -3, DY: 5, Wheel: 1}) {
		t.Fatalf("%+v %v", motion, ok)
	}
	// buttons beyond the third (4 and 9) are not the desktop's three
	if motion, _ := m.Read([]byte{0x08, 0x01, 0, 0, 0, 0, 0}); motion.Buttons != 0 {
		t.Fatalf("buttons %#x", motion.Buttons)
	}
}

func TestMapsThatHoldNoMouseOrAreBrokenAreRefused(t *testing.T) {
	keyboardOnly := twelveBit[:25]
	cases := map[string]struct {
		reportMap []byte
		want      error
	}{
		"nothing":               {nil, ErrNoMouse},
		"a keyboard alone":      {keyboardOnly, ErrNoMouse},
		"cut in an item":        {plain[:len(plain)-9], ErrMalformed},
		"an item with no data":  {[]byte{0x05}, ErrMalformed},
		"a long item":           {[]byte{0xfe, 0x02, 0x00, 1, 2}, ErrMalformed},
		"too long a map":        {make([]byte, MaxMapBytes+1), ErrMalformed},
		"a report of megabytes": {[]byte{0x75, 0xff, 0x95, 0xff, 0x81, 0x03}, ErrMalformed},
	}
	for name, c := range cases {
		if _, err := FindMouse(c.reportMap); !errors.Is(err, c.want) {
			t.Errorf("%s: %v, wanted %v", name, err, c.want)
		}
	}
	absolute := append([]byte{}, plain...)
	absolute[len(absolute)-3] = 0x02 // the axes are places, not movement: a tablet's
	if _, err := FindMouse(absolute); !errors.Is(err, ErrNoMouse) {
		t.Fatalf("a device that says where it is, not how far it moved: %v", err)
	}
}

func TestAFieldOutsideItsReportReadsAsNought(t *testing.T) {
	if (Field{Bit: 60, Bits: 8}).value([]byte{0xff, 0xff}) != 0 || (Field{Bits: 40}).value(make([]byte, 8)) != 0 || (Field{}).value([]byte{1}) != 0 {
		t.Fatal("a field past the report's end, or wider than is read, gave a value")
	}
	if (Mouse{}).Bytes != 0 {
		t.Fatal("the zero mouse has a length")
	}
	if _, ok := (Mouse{}).Read([]byte{1, 2, 3, 4}); ok {
		t.Fatal("a mouse that was never found read a report")
	}
}

func BenchmarkFindMouse(b *testing.B) {
	for b.Loop() {
		_, _ = FindMouse(twelveBit)
	}
}

func BenchmarkRead(b *testing.B) {
	m, _ := FindMouse(twelveBit)
	report := []byte{0x05, 0x00, 0xfd, 0x5f, 0x00, 0x01, 0x00}
	for b.Loop() {
		_, _ = m.Read(report)
	}
}
