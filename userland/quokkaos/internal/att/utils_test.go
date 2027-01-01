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

func TestCharacteristics(t *testing.T) {
	if got := CharacteristicsRequest(0x10, 0x20); !bytes.Equal(got, []byte{0x08, 0x10, 0, 0x20, 0, 0x03, 0x28}) {
		t.Errorf("% x", got)
	}
	got, err := ParseCharacteristics([]byte{0x09, 7, 0x11, 0, 0x12, 0x12, 0, 0x33, 0x2a, 0x13, 0, 0x06, 0x14, 0, 0x4e, 0x2a})
	if err != nil || len(got) != 2 || got[0].Declared != 0x11 || got[0].Value != 0x12 || got[0].Properties&PropertyNotify == 0 || got[0].Name.String() != "2a33" {
		t.Fatalf("%+v, %v", got, err)
	}
	if got[1].Name.String() != "2a4e" || got[1].Properties&PropertyNotify != 0 {
		t.Errorf("%+v", got[1])
	}
	for name, bad := range map[string][]byte{
		"a name of 3 bytes":              {0x09, 8, 0x11, 0, 0x12, 0x12, 0, 1, 2, 3},
		"a value before its declaration": {0x09, 7, 0x11, 0, 0x12, 0x05, 0, 0x33, 0x2a},
		"a declaration at handle 0":      {0x09, 7, 0, 0, 0x12, 0x12, 0, 0x33, 0x2a},
		"cut short":                      {0x09, 7, 0x11, 0, 0x12},
	} {
		if _, err := ParseCharacteristics(bad); !errors.Is(err, ErrMalformed) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestWriteAndNotice(t *testing.T) {
	if got := WriteRequest(0x0013, NotifyOn()); !bytes.Equal(got, []byte{0x12, 0x13, 0, 1, 0}) {
		t.Errorf("% x", got)
	}
	n, ok := ParseNotice([]byte{0x1b, 0x12, 0, 1, 0xff, 2})
	if !ok || n.Handle != 0x12 || !bytes.Equal(n.Value, []byte{1, 0xff, 2}) {
		t.Errorf("%+v %v", n, ok)
	}
	if n, ok = ParseNotice([]byte{0x1b, 0x12, 0}); !ok || len(n.Value) != 0 {
		t.Errorf("an empty notice: %+v %v", n, ok)
	}
	for _, other := range [][]byte{nil, {0x1b, 0x12}, {0x1d, 0x12, 0, 1}} {
		if _, ok := ParseNotice(other); ok {
			t.Errorf("% x was taken for a notice", other)
		}
	}
}

func TestFindInfo(t *testing.T) {
	if got := FindInfoRequest(0x13, 0x15); !bytes.Equal(got, []byte{0x04, 0x13, 0, 0x15, 0}) {
		t.Errorf("% x", got)
	}
	got, err := ParseFindInfo([]byte{0x05, 1, 0x13, 0, 0x02, 0x29, 0x14, 0, 0x08, 0x29})
	if err != nil || len(got) != 2 || got[0].Handle != 0x13 || !got[0].Type.Is(TypeNotifySwitch) || got[1].Type.Is(TypeNotifySwitch) {
		t.Fatalf("%+v, %v", got, err)
	}
	long := append([]byte{0x05, 2, 0x20, 0}, bytes.Repeat([]byte{7}, 16)...)
	if got, err = ParseFindInfo(long); err != nil || len(got) != 1 || len(got[0].Type) != 16 || got[0].Type.Is(0x0707) {
		t.Errorf("long types: %+v, %v", got, err)
	}
	for name, bad := range map[string][]byte{"empty": nil, "a format of 3": {0x05, 3, 1, 0, 2, 0}, "no pairs": {0x05, 1}, "half a pair": {0x05, 1, 0x13, 0, 0x02}, "another unit": {0x09, 1, 0x13, 0, 2, 0x29}} {
		if _, err := ParseFindInfo(bad); !errors.Is(err, ErrMalformed) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestWriteCommand(t *testing.T) {
	if got := WriteCommand(0x0014, []byte{0}); !bytes.Equal(got, []byte{0x52, 0x14, 0, 0}) {
		t.Errorf("% x", got)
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

func BenchmarkCharacteristicsRequest(b *testing.B) {
	for b.Loop() {
		_ = CharacteristicsRequest(1, 0xffff)
	}
}

func BenchmarkParseCharacteristics(b *testing.B) {
	pdu := []byte{0x09, 7, 0x11, 0, 0x12, 0x12, 0, 0x33, 0x2a}
	for b.Loop() {
		_, _ = ParseCharacteristics(pdu)
	}
}

func BenchmarkWriteRequest(b *testing.B) {
	for b.Loop() {
		_ = WriteRequest(0x13, NotifyOn())
	}
}

func BenchmarkNotifyOn(b *testing.B) {
	for b.Loop() {
		_ = NotifyOn()
	}
}

func BenchmarkParseNotice(b *testing.B) {
	pdu := []byte{0x1b, 0x12, 0, 1, 0xff, 2}
	for b.Loop() {
		_, _ = ParseNotice(pdu)
	}
}

func BenchmarkIs(b *testing.B) {
	u := UUID{0x02, 0x29}
	for b.Loop() {
		_ = u.Is(TypeNotifySwitch)
	}
}

func BenchmarkFindInfoRequest(b *testing.B) {
	for b.Loop() {
		_ = FindInfoRequest(1, 0xffff)
	}
}

func BenchmarkParseFindInfo(b *testing.B) {
	pdu := []byte{0x05, 1, 0x13, 0, 0x02, 0x29}
	for b.Loop() {
		_, _ = ParseFindInfo(pdu)
	}
}

func BenchmarkWriteCommand(b *testing.B) {
	for b.Loop() {
		_ = WriteCommand(0x14, []byte{0})
	}
}

func TestReadsAreAskedAndTheirAnswersRead(t *testing.T) {
	if got := ReadRequest(0x0021); !bytes.Equal(got, []byte{0x0a, 0x21, 0x00}) {
		t.Fatalf("% x", got)
	}
	if got := ReadBlobRequest(0x0021, 0x0016); !bytes.Equal(got, []byte{0x0c, 0x21, 0x00, 0x16, 0x00}) {
		t.Fatalf("% x", got)
	}
	if v, err := ParseRead([]byte{0x0b, 1, 2, 3}); err != nil || !bytes.Equal(v, []byte{1, 2, 3}) {
		t.Fatalf("% x %v", v, err)
	}
	if v, err := ParseRead([]byte{0x0d}); err != nil || len(v) != 0 {
		t.Fatalf("an empty rest: % x %v", v, err)
	}
	if _, err := ParseRead([]byte{0x13}); err == nil {
		t.Fatal("another answer was read as a value")
	}
	if _, err := ParseRead(nil); err == nil {
		t.Fatal("nothing was read as a value")
	}
}
