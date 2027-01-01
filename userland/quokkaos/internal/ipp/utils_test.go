package ipp

import (
	"bytes"
	"errors"
	"io"
	"testing"
)

// The Get-Printer-Attributes request of RFC 8010's appendix, by hand.
var sample = []byte{
	0x01, 0x01, 0x00, 0x0b, 0x00, 0x00, 0x00, 0x01,
	0x01,
	0x47, 0x00, 0x12, 'a', 't', 't', 'r', 'i', 'b', 'u', 't', 'e', 's', '-', 'c', 'h', 'a', 'r', 's', 'e', 't', 0x00, 0x05, 'u', 't', 'f', '-', '8',
	0x44, 0x00, 0x03, 'k', 'e', 'y', 0x00, 0x01, 'a',
	0x44, 0x00, 0x00, 0x00, 0x01, 'b',
	0x02,
	0x21, 0x00, 0x01, 'n', 0x00, 0x04, 0xff, 0xff, 0xff, 0xfe,
	0x03,
}

func TestDecodeReadsGroupsValuesAndLeavesTheDocument(t *testing.T) {
	from := bytes.NewReader(append(append([]byte{}, sample...), 'D', 'O', 'C'))
	m, err := Decode(from)
	if err != nil {
		t.Fatal(err)
	}
	if m.Major != 1 || m.Minor != 1 || m.Code != OpGetPrinterAttributes || m.RequestID != 1 || len(m.Groups) != 2 {
		t.Fatalf("head or groups wrong: %+v", m)
	}
	if got := m.Texts("key"); len(got) != 2 || got[0] != "a" || got[1] != "b" {
		t.Fatalf("further values: %v", got)
	}
	if n, err := m.Number("n"); err != nil || n != -2 {
		t.Fatalf("number: %d %v", n, err)
	}
	rest, _ := io.ReadAll(from)
	if string(rest) != "DOC" {
		t.Fatalf("the document was read into: %q", rest)
	}
}

func TestEncodeIsWhatDecodeRead(t *testing.T) {
	m, err := Decode(bytes.NewReader(sample))
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(m.Encode(), sample) {
		t.Fatalf("not the same bytes:\n%x\n%x", m.Encode(), sample)
	}
}

func TestARequestBeginsWithCharsetAndLanguage(t *testing.T) {
	m := NewRequest(OpPrintJob, 7)
	m.Add(TagOperation, "printer-uri", String(TagURI, "ipp://printer/ipp/print"))
	m.Add(TagJob, "copies", Integer(2))
	m.Add(TagJob, "printer-resolution", Resolution(300, 300))
	back, err := Decode(bytes.NewReader(m.Encode()))
	if err != nil {
		t.Fatal(err)
	}
	first := back.Groups[0].Attributes
	if first[0].Name != "attributes-charset" || first[1].Name != "attributes-natural-language" || back.Text("printer-uri") != "ipp://printer/ipp/print" {
		t.Fatalf("order or values wrong: %+v", first)
	}
	res, _ := back.Find("printer-resolution")
	if x, y, err := res.Values[0].DotsAnInch(); err != nil || x != 300 || y != 300 {
		t.Fatalf("resolution: %d %d %v", x, y, err)
	}
	if r := NewResponse(back, StatusOK); r.RequestID != 7 || r.Major != 2 || r.Code != StatusOK {
		t.Fatalf("response head: %+v", r)
	}
}

func TestValuesOfTheWrongLengthAreRefused(t *testing.T) {
	if _, err := (Value{Tag: TagInteger, Bytes: []byte{1, 2}}).Int(); !errors.Is(err, ErrWrongLength) {
		t.Fatal("a short number was read")
	}
	if _, _, err := Integer(3).DotsAnInch(); !errors.Is(err, ErrWrongLength) {
		t.Fatal("a number was read as a resolution")
	}
	if _, err := (Message{}).Number("none"); !errors.Is(err, ErrNotFound) {
		t.Fatal("a missing attribute gave a number")
	}
	if Boolean(true).Bytes[0] != 1 || Boolean(false).Bytes[0] != 0 || Enum(5).Tag != TagEnum || (Message{}).Text("x") != "" {
		t.Fatal("small values")
	}
}

func TestMessagesThatAreNotWholeOrNotIPPAreRefused(t *testing.T) {
	cases := map[string]struct {
		bytes []byte
		want  error
	}{
		"nothing":              {nil, ErrTruncated},
		"head only":            {sample[:8], ErrTruncated},
		"cut in a name":        {sample[:14], ErrTruncated},
		"cut in a value":       {sample[:len(sample)-3], ErrTruncated},
		"no end tag":           {sample[:len(sample)-1], ErrTruncated},
		"a value, no group":    {[]byte{1, 1, 0, 2, 0, 0, 0, 1, 0x44, 0, 1, 'k', 0, 1, 'v', 3}, ErrNoGroup},
		"a value with no name": {[]byte{1, 1, 0, 2, 0, 0, 0, 1, 0x01, 0x44, 0, 0, 0, 1, 'v', 3}, ErrNoName},
		"tag nought":           {[]byte{1, 1, 0, 2, 0, 0, 0, 1, 0x00, 3}, ErrBadTag},
	}
	for name, c := range cases {
		if _, err := Decode(bytes.NewReader(c.bytes)); !errors.Is(err, c.want) {
			t.Errorf("%s: %v, wanted %v", name, err, c.want)
		}
	}
}

// endless gives the same attribute for ever: a peer that never ends its message.
type endless struct{ at int }

func (e *endless) Read(p []byte) (int, error) {
	unit := []byte{0x44, 0x00, 0x01, 'k', 0x00, 0x01, 'v'}
	for i := range p {
		p[i] = unit[e.at%len(unit)]
		e.at++
	}
	return len(p), nil
}

func TestAMessageWithoutEndIsGivenUp(t *testing.T) {
	head := []byte{2, 0, 0, 2, 0, 0, 0, 1, 0x01}
	if _, err := Decode(io.MultiReader(bytes.NewReader(head), &endless{})); !errors.Is(err, ErrTooLarge) {
		t.Fatalf("an endless message: %v", err)
	}
}

func BenchmarkDecode(b *testing.B) {
	for b.Loop() {
		_, _ = Decode(bytes.NewReader(sample))
	}
}

func BenchmarkEncode(b *testing.B) {
	m, _ := Decode(bytes.NewReader(sample))
	for b.Loop() {
		_ = m.Encode()
	}
}
