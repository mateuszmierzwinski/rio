package hci

import (
	"bytes"
	"errors"
	"testing"
)

func TestCommand(t *testing.T) {
	got, err := Command(OpReset, nil)
	if err != nil || !bytes.Equal(got, []byte{1, 0x03, 0x0c, 0}) {
		t.Fatalf("reset: %x, %v", got, err)
	}
	got, err = Command(OpLESetScanEnable, []byte{1, 0})
	if err != nil || !bytes.Equal(got, []byte{1, 0x0c, 0x20, 2, 1, 0}) {
		t.Fatalf("scan enable: %x, %v", got, err)
	}
	if _, err = Command(OpReset, make([]byte, 256)); !errors.Is(err, ErrTooLong) {
		t.Fatalf("256 parameters: %v", err)
	}
}

func TestParseEvent(t *testing.T) {
	e, err := ParseEvent([]byte{4, 0x0e, 4, 1, 0x03, 0x0c, 0})
	if err != nil || e.Code != EventCommandComplete || len(e.Parameters) != 4 {
		t.Fatalf("command complete: %+v, %v", e, err)
	}
	for name, packet := range map[string][]byte{
		"empty":         nil,
		"data":          {2, 0x0e, 0},
		"says too much": {4, 0x0e, 5, 1, 2},
		"says too few":  {4, 0x0e, 1, 1, 2},
	} {
		if _, err := ParseEvent(packet); !errors.Is(err, ErrNotAnEvent) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestAnswerOf(t *testing.T) {
	a, ok := AnswerOf(Event{Code: EventCommandComplete, Parameters: []byte{1, 0x01, 0x10, 0, 10, 11}})
	if !ok || a.Opcode != OpReadLocalVersion || a.Status != 0 || !bytes.Equal(a.Return, []byte{10, 11}) {
		t.Fatalf("complete: %+v %v", a, ok)
	}
	a, ok = AnswerOf(Event{Code: EventCommandStatus, Parameters: []byte{0x0c, 1, 0x01, 0x04}})
	if !ok || a.Opcode != OpInquiry || a.Status != 0x0c || len(a.Return) != 0 {
		t.Fatalf("status: %+v %v", a, ok)
	}
	if _, ok = AnswerOf(Event{Code: EventCommandComplete, Parameters: []byte{1, 2, 3}}); ok {
		t.Fatal("a short Command Complete was believed")
	}
	if _, ok = AnswerOf(Event{Code: EventLEMeta, Parameters: []byte{1, 2, 3, 4}}); ok {
		t.Fatal("another event was taken for an answer")
	}
}

func TestParseLocalVersion(t *testing.T) {
	v, err := ParseLocalVersion([]byte{10, 0x0b, 0x00, 10, 0x5d, 0x00, 0x61, 0x87})
	want := LocalVersion{HCIVersion: 10, HCIRevision: 0x000b, LMPVersion: 10, Manufacturer: 0x005d, LMPSubversion: 0x8761}
	if err != nil || v != want {
		t.Fatalf("%+v, %v", v, err)
	}
	if _, err = ParseLocalVersion([]byte{1, 2, 3}); !errors.Is(err, ErrShort) {
		t.Fatalf("short: %v", err)
	}
}

func TestParseAddress(t *testing.T) {
	a, err := ParseAddress([]byte{1, 2, 3, 4, 5, 6, 7})
	if err != nil || a != (Address{1, 2, 3, 4, 5, 6}) {
		t.Fatalf("%v, %v", a, err)
	}
	if _, err = ParseAddress([]byte{1, 2, 3, 4, 5}); !errors.Is(err, ErrShort) {
		t.Fatalf("short: %v", err)
	}
}

// twoReports is an advertising report event with two reports: three bytes of data, then none.
var twoReports = Event{Code: EventLEMeta, Parameters: []byte{
	SubeventAdvertisingReport, 2,
	0, 1, 1, 2, 3, 4, 5, 6, 3, 0x02, 0x01, 0x06, 0xc4,
	3, 0, 6, 5, 4, 3, 2, 1, 0, 0xb0,
}}

func TestParseAdvertisements(t *testing.T) {
	ads, err := ParseAdvertisements(twoReports)
	if err != nil || len(ads) != 2 {
		t.Fatalf("%d reports, %v", len(ads), err)
	}
	if ads[0].AddressKind != 1 || ads[0].Address != (Address{1, 2, 3, 4, 5, 6}) || len(ads[0].Data) != 3 || ads[0].RSSI != -60 {
		t.Errorf("first: %+v", ads[0])
	}
	if ads[1].Kind != 3 || len(ads[1].Data) != 0 || ads[1].RSSI != -80 {
		t.Errorf("second: %+v", ads[1])
	}
	if ads, err = ParseAdvertisements(Event{Code: EventCommandComplete, Parameters: []byte{2, 1}}); ads != nil || err != nil {
		t.Errorf("another event: %v, %v", ads, err)
	}
}

func TestParseAdvertisementsThatLie(t *testing.T) {
	cut := Event{Code: EventLEMeta, Parameters: twoReports.Parameters[:len(twoReports.Parameters)-1]}
	if ads, err := ParseAdvertisements(cut); !errors.Is(err, ErrShort) || len(ads) != 1 {
		t.Errorf("cut by a byte: %d reports, %v", len(ads), err)
	}
	long := Event{Code: EventLEMeta, Parameters: []byte{SubeventAdvertisingReport, 1, 0, 0, 1, 2, 3, 4, 5, 6, 200, 1, 2}}
	if ads, err := ParseAdvertisements(long); !errors.Is(err, ErrShort) || len(ads) != 0 {
		t.Errorf("data longer than the event: %d reports, %v", len(ads), err)
	}
	many := Event{Code: EventLEMeta, Parameters: []byte{SubeventAdvertisingReport, 255}}
	if ads, err := ParseAdvertisements(many); !errors.Is(err, ErrShort) || len(ads) != 0 {
		t.Errorf("255 reports in no bytes: %d reports, %v", len(ads), err)
	}
}

func BenchmarkCommand(b *testing.B) {
	for b.Loop() {
		_, _ = Command(OpLESetScanEnable, []byte{1, 0})
	}
}

func BenchmarkParseEvent(b *testing.B) {
	packet := []byte{4, 0x0e, 4, 1, 0x03, 0x0c, 0}
	for b.Loop() {
		_, _ = ParseEvent(packet)
	}
}

func BenchmarkAnswerOf(b *testing.B) {
	e := Event{Code: EventCommandComplete, Parameters: []byte{1, 0x01, 0x10, 0, 10, 11}}
	for b.Loop() {
		_, _ = AnswerOf(e)
	}
}

func BenchmarkParseLocalVersion(b *testing.B) {
	ret := []byte{10, 0x0b, 0x00, 10, 0x5d, 0x00, 0x61, 0x87}
	for b.Loop() {
		_, _ = ParseLocalVersion(ret)
	}
}

func BenchmarkParseAddress(b *testing.B) {
	ret := []byte{1, 2, 3, 4, 5, 6}
	for b.Loop() {
		_, _ = ParseAddress(ret)
	}
}

func BenchmarkParseAdvertisements(b *testing.B) {
	for b.Loop() {
		_, _ = ParseAdvertisements(twoReports)
	}
}
