package att

import (
	"bytes"
	"errors"
	"testing"
)

func TestExchangeMTU(t *testing.T) {
	if got := ExchangeMTURequest(247); !bytes.Equal(got, []byte{0x02, 247, 0}) {
		t.Errorf("% x", got)
	}
	if mtu, err := ParseMTU([]byte{0x03, 0x05, 0x02}); err != nil || mtu != 517 {
		t.Errorf("%d, %v", mtu, err)
	}
	for _, bad := range [][]byte{nil, {0x03, 1}, {0x02, 1, 0}, {0x03, 1, 0, 0}} {
		if _, err := ParseMTU(bad); !errors.Is(err, ErrMalformed) {
			t.Errorf("% x: %v", bad, err)
		}
	}
}

func TestRanged(t *testing.T) {
	if got := ranged(0x55, 0x0102, 0x0304, 0x0506); !bytes.Equal(got, []byte{0x55, 2, 1, 4, 3, 6, 5}) {
		t.Errorf("% x", got)
	}
}

func TestRequests(t *testing.T) {
	if got := PrimaryServicesRequest(0x0010); !bytes.Equal(got, []byte{0x10, 0x10, 0, 0xff, 0xff, 0x00, 0x28}) {
		t.Errorf("services: % x", got)
	}
	if got := ReadByTypeRequest(1, 7, TypeDeviceName); !bytes.Equal(got, []byte{0x08, 1, 0, 7, 0, 0x00, 0x2a}) {
		t.Errorf("by type: % x", got)
	}
}

func TestParseRefusal(t *testing.T) {
	r, ok := ParseRefusal([]byte{0x01, 0x10, 0x20, 0x00, 0x0a})
	if !ok || r != (Refusal{Request: 0x10, Handle: 0x20, Code: CodeAttributeNotFound}) || r.Error() == "" {
		t.Errorf("%+v, %v", r, ok)
	}
	if _, ok = ParseRefusal([]byte{0x01, 0x10, 0x20, 0x00}); ok {
		t.Error("a short refusal was believed")
	}
	if _, ok = ParseRefusal([]byte{0x11, 0x10, 0x20, 0x00, 0x0a}); ok {
		t.Error("another unit was taken for a refusal")
	}
}

func TestEntries(t *testing.T) {
	got, err := entries([]byte{0x09, 3, 1, 2, 3, 4, 5, 6}, 0x09, 2)
	if err != nil || len(got) != 2 || !bytes.Equal(got[1], []byte{4, 5, 6}) {
		t.Fatalf("%v, %v", got, err)
	}
	for name, bad := range map[string][]byte{
		"empty":             nil,
		"another unit":      {0x11, 3, 1, 2, 3},
		"no entries":        {0x09, 3},
		"a length of 0":     {0x09, 0, 1, 2},
		"under the least":   {0x09, 1, 1, 2},
		"not a whole count": {0x09, 3, 1, 2, 3, 4},
	} {
		if _, err := entries(bad, 0x09, 2); !errors.Is(err, ErrMalformed) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestParseServices(t *testing.T) {
	got, err := ParseServices([]byte{0x11, 6, 1, 0, 7, 0, 0x00, 0x18, 8, 0, 0x0b, 0, 0x01, 0x18})
	if err != nil || len(got) != 2 || got[0].Start != 1 || got[0].End != 7 || got[0].Name.String() != "1800" || got[1].Name.String() != "1801" {
		t.Fatalf("%+v, %v", got, err)
	}
	long := append([]byte{0x11, 20, 0x10, 0, 0x20, 0}, bytes.Repeat([]byte{0xab}, 16)...)
	if got, err = ParseServices(long); err != nil || len(got) != 1 || len(got[0].Name) != 16 {
		t.Errorf("a long name: %+v, %v", got, err)
	}
	for name, bad := range map[string][]byte{
		"a name of 3 bytes":         {0x11, 7, 1, 0, 7, 0, 1, 2, 3},
		"ends before it starts":     {0x11, 6, 9, 0, 7, 0, 0x00, 0x18},
		"starts at handle 0":        {0x11, 6, 0, 0, 7, 0, 0x00, 0x18},
		"cut inside an entry":       {0x11, 6, 1, 0, 7, 0, 0x00},
		"the answer to another ask": {0x09, 6, 1, 0, 7, 0, 0x00, 0x18},
	} {
		if _, err := ParseServices(bad); !errors.Is(err, ErrMalformed) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestParseAttributes(t *testing.T) {
	got, err := ParseAttributes([]byte{0x09, 5, 3, 0, 'R', 'I', 'O'})
	if err != nil || len(got) != 1 || got[0].Handle != 3 || string(got[0].Value) != "RIO" {
		t.Fatalf("%+v, %v", got, err)
	}
	if _, err = ParseAttributes([]byte{0x09, 5, 3, 0, 'R'}); !errors.Is(err, ErrMalformed) {
		t.Errorf("cut short: %v", err)
	}
}

func TestUUIDString(t *testing.T) {
	long := UUID{0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, 0x00, 0x10, 0x00, 0x00, 0x12, 0x18, 0x00, 0x00}
	if got := long.String(); got != "00001812-0000-1000-8000-00805f9b34fb" {
		t.Errorf("%s", got)
	}
	if got := (UUID{1, 2, 3}).String(); got != "(3 bytes)" {
		t.Errorf("%s", got)
	}
}

func TestIsRequest(t *testing.T) {
	for _, op := range []byte{0x02, 0x04, 0x08, 0x0a, 0x10, 0x12, 0x16, 0x18} {
		if !isRequest(op) {
			t.Errorf("%02x is a request", op)
		}
	}
	for _, op := range []byte{0x00, 0x01, 0x03, 0x09, 0x11, 0x1b, 0x1d, 0x52, 0xd2, 0x1e, 0x14, 0x1a} {
		if isRequest(op) {
			t.Errorf("%02x is not a request", op)
		}
	}
}

func TestAnswerWithNothingToServe(t *testing.T) {
	if got := AnswerWithNothingToServe([]byte{0x02, 0x05, 0x02}); !bytes.Equal(got, []byte{0x03, 23, 0}) {
		t.Errorf("a request for a unit size: % x", got)
	}
	if got := AnswerWithNothingToServe([]byte{0x10, 1, 0, 0xff, 0xff, 0, 0x28}); !bytes.Equal(got, []byte{0x01, 0x10, 0, 0, 0x06}) {
		t.Errorf("a search for services: % x", got)
	}
	for _, quiet := range [][]byte{nil, {0x1b, 3, 0, 1}, {0x11, 6}, {0x52, 3, 0, 1}} {
		if got := AnswerWithNothingToServe(quiet); got != nil {
			t.Errorf("% x was answered with % x", quiet, got)
		}
	}
}

func BenchmarkExchangeMTURequest(b *testing.B) {
	for b.Loop() {
		_ = ExchangeMTURequest(247)
	}
}

func BenchmarkParseMTU(b *testing.B) {
	pdu := []byte{0x03, 0x05, 0x02}
	for b.Loop() {
		_, _ = ParseMTU(pdu)
	}
}

func BenchmarkRanged(b *testing.B) {
	for b.Loop() {
		_ = ranged(0x10, 1, 0xffff, 0x2800)
	}
}

func BenchmarkPrimaryServicesRequest(b *testing.B) {
	for b.Loop() {
		_ = PrimaryServicesRequest(1)
	}
}

func BenchmarkReadByTypeRequest(b *testing.B) {
	for b.Loop() {
		_ = ReadByTypeRequest(1, 7, TypeDeviceName)
	}
}

func BenchmarkParseRefusal(b *testing.B) {
	pdu := []byte{0x01, 0x10, 0x20, 0x00, 0x0a}
	for b.Loop() {
		_, _ = ParseRefusal(pdu)
	}
}

func BenchmarkEntries(b *testing.B) {
	pdu := []byte{0x09, 3, 1, 2, 3, 4, 5, 6}
	for b.Loop() {
		_, _ = entries(pdu, 0x09, 2)
	}
}

func BenchmarkParseServices(b *testing.B) {
	pdu := []byte{0x11, 6, 1, 0, 7, 0, 0x00, 0x18, 8, 0, 0x0b, 0, 0x01, 0x18}
	for b.Loop() {
		_, _ = ParseServices(pdu)
	}
}

func BenchmarkParseAttributes(b *testing.B) {
	pdu := []byte{0x09, 5, 3, 0, 'R', 'I', 'O'}
	for b.Loop() {
		_, _ = ParseAttributes(pdu)
	}
}

func BenchmarkIsRequest(b *testing.B) {
	for b.Loop() {
		_ = isRequest(0x10)
	}
}

func BenchmarkAnswerWithNothingToServe(b *testing.B) {
	pdu := []byte{0x10, 1, 0, 0xff, 0xff, 0, 0x28}
	for b.Loop() {
		_ = AnswerWithNothingToServe(pdu)
	}
}
