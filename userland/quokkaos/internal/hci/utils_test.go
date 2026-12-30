package hci

import (
	"bytes"
	"errors"
	"strings"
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

func TestLECreateConnection(t *testing.T) {
	p := LECreateConnection(Address{1, 2, 3, 4, 5, 6}, 1)
	if len(p) != 25 || p[5] != 1 || !bytes.Equal(p[6:12], []byte{1, 2, 3, 4, 5, 6}) || p[12] != 0 || p[19] != 0xc8 {
		t.Errorf("% x", p)
	}
}

// aConnection is an LE Connection Complete: handle 0x0040, a random address, every 40 units, given up after 200.
var aConnection = Event{Code: EventLEMeta, Parameters: []byte{
	SubeventConnectionComplete, 0, 0x40, 0x00, 0, 1, 6, 5, 4, 3, 2, 1, 40, 0, 0, 0, 200, 0, 1,
}}

func TestParseLEConnection(t *testing.T) {
	c, status, ok := ParseLEConnection(aConnection)
	want := Connection{Handle: 0x40, Peer: Address{6, 5, 4, 3, 2, 1}, PeerKind: 1, Interval: 40, Supervision: 200}
	if !ok || status != 0 || c != want {
		t.Fatalf("%+v, %d, %v", c, status, ok)
	}
	failed := Event{Code: EventLEMeta, Parameters: bytes.Clone(aConnection.Parameters)}
	failed.Parameters[1] = 0x3e
	if _, status, ok = ParseLEConnection(failed); !ok || status != 0x3e {
		t.Errorf("one that failed: %d, %v", status, ok)
	}
	short := Event{Code: EventLEMeta, Parameters: aConnection.Parameters[:18]}
	if _, _, ok = ParseLEConnection(short); ok {
		t.Error("a short event was believed")
	}
	if _, _, ok = ParseLEConnection(twoReports); ok {
		t.Error("an advertising report was taken for a connection")
	}
}

func TestParseDisconnection(t *testing.T) {
	handle, reason, ok := ParseDisconnection(Event{Code: EventDisconnectionComplete, Parameters: []byte{0, 0x40, 0x00, 0x13}})
	if !ok || handle != 0x40 || reason != 0x13 {
		t.Fatalf("%x, %x, %v", handle, reason, ok)
	}
	for name, e := range map[string]Event{
		"short":         {Code: EventDisconnectionComplete, Parameters: []byte{0, 0x40, 0}},
		"failed":        {Code: EventDisconnectionComplete, Parameters: []byte{2, 0x40, 0, 0x13}},
		"another event": {Code: EventCommandStatus, Parameters: []byte{0, 0x40, 0, 0x13}},
	} {
		if _, _, ok = ParseDisconnection(e); ok {
			t.Errorf("%s was believed", name)
		}
	}
}

func TestParseCompleted(t *testing.T) {
	got := ParseCompleted(Event{Code: EventCompletedPackets, Parameters: []byte{2, 0x40, 0, 3, 0, 0x41, 0x00, 1, 0}})
	if len(got) != 2 || got[0] != (Completed{Handle: 0x40, Packets: 3}) || got[1] != (Completed{Handle: 0x41, Packets: 1}) {
		t.Fatalf("%+v", got)
	}
	if got = ParseCompleted(Event{Code: EventCompletedPackets, Parameters: []byte{200, 0x40, 0, 3, 0, 9}}); len(got) != 1 {
		t.Errorf("200 entries in five bytes: %+v", got)
	}
	if got = ParseCompleted(Event{Code: EventCompletedPackets}); got != nil {
		t.Errorf("no parameters: %+v", got)
	}
	if got = ParseCompleted(aConnection); got != nil {
		t.Errorf("another event: %+v", got)
	}
}

func TestParseLEBufferSize(t *testing.T) {
	if b, err := ParseLEBufferSize([]byte{27, 0, 8}); err != nil || b != (BufferSize{PacketBytes: 27, Packets: 8}) {
		t.Errorf("%+v, %v", b, err)
	}
	if _, err := ParseLEBufferSize([]byte{27, 0}); !errors.Is(err, ErrShort) {
		t.Errorf("short: %v", err)
	}
}

func TestDataPacket(t *testing.T) {
	got, err := DataPacket(Data{Handle: 0x40, First: true, Payload: []byte{9, 8, 7}})
	if err != nil || !bytes.Equal(got, []byte{2, 0x40, 0x00, 3, 0, 9, 8, 7}) {
		t.Fatalf("% x, %v", got, err)
	}
	if got, _ = DataPacket(Data{Handle: 0x40, Payload: []byte{1}}); got[2] != 0x10 {
		t.Errorf("a piece that goes on: % x", got)
	}
	if _, err = DataPacket(Data{Payload: make([]byte, MaxData+1)}); !errors.Is(err, ErrTooLong) {
		t.Errorf("too long: %v", err)
	}
}

func TestParseData(t *testing.T) {
	d, err := ParseData([]byte{2, 0x40, 0x20, 3, 0, 9, 8, 7})
	if err != nil || d.Handle != 0x40 || !d.First || !bytes.Equal(d.Payload, []byte{9, 8, 7}) {
		t.Fatalf("%+v, %v", d, err)
	}
	if d, err = ParseData([]byte{2, 0x40, 0x10, 1, 0, 9}); err != nil || d.First {
		t.Errorf("a piece that goes on: %+v, %v", d, err)
	}
	for name, packet := range map[string][]byte{
		"empty":         nil,
		"an event":      {4, 0x40, 0x20, 0, 0},
		"says too much": {2, 0x40, 0x20, 9, 0, 1},
		"says too few":  {2, 0x40, 0x20, 0, 0, 1},
	} {
		if _, err := ParseData(packet); !errors.Is(err, ErrNotData) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestAddressFromText(t *testing.T) {
	a, err := AddressFromText("a1:b2:c3:d4:e5:F6")
	if err != nil || a != (Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}) {
		t.Fatalf("% x, %v", a, err)
	}
	for _, bad := range []string{"", "a1:b2:c3:d4:e5", "a1b2c3d4e5f6", "a1:b2:c3:d4:e5:zz", "a1:b2:c3:d4:e5:f6:07", "a1:b2:c3:d4:e5:f"} {
		if _, err := AddressFromText(bad); !errors.Is(err, ErrNotAnAddress) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestShowable(t *testing.T) {
	if got := showable([]byte("MX Anywhere 2S")); got != "MX Anywhere 2S" {
		t.Errorf("%q", got)
	}
	if got := showable([]byte("evil\ndevice aa:bb 1 1\x00\x1b[2J")); strings.ContainsAny(got, "\n\x00\x1b") {
		t.Errorf("control characters kept: %q", got)
	}
	if got := showable(bytes.Repeat([]byte("a"), 300)); len(got) != MaxName {
		t.Errorf("%d characters", len(got))
	}
	if got := showable([]byte{0xff, 0xfe, 'o', 'k'}); got != "ok" {
		t.Errorf("bytes that are no text: %q", got)
	}
}

func TestParseHeard(t *testing.T) {
	data := []byte{2, 0x01, 0x06, 3, 0x19, 0xc2, 0x03, 4, 0x08, 'M', 'X', ' ', 6, 0x09, 'M', 'o', 'u', 's', 'e'}
	if h := ParseHeard(data); h.Name != "Mouse" || h.Appearance != 0x03c2 {
		t.Errorf("%+v", h)
	}
	if h := ParseHeard([]byte{6, 0x09, 'M', 'o', 'u', 's', 'e', 3, 0x08, 'M', 'X'}); h.Name != "Mouse" {
		t.Errorf("a short name after the full one: %+v", h)
	}
	for name, bad := range map[string][]byte{
		"nothing":                 nil,
		"a length past the end":   {9, 0x09, 'a'},
		"a length of nothing":     {0, 0x09, 'a'},
		"an appearance too short": {2, 0x19, 0xc2},
	} {
		if h := ParseHeard(bad); h != (Heard{}) {
			t.Errorf("%s: %+v", name, h)
		}
	}
	if h := ParseHeard([]byte{3, 0x09, 'o', 'k', 200, 0x09}); h.Name != "ok" {
		t.Errorf("what came before a broken field is kept: %+v", h)
	}
}

func TestAddressText(t *testing.T) {
	a := Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}
	if a.Text() != "a1:b2:c3:d4:e5:f6" {
		t.Errorf("%s", a.Text())
	}
	if back, err := AddressFromText(a.Text()); err != nil || back != a {
		t.Errorf("there and back: %v, %v", back, err)
	}
}

func TestLEStartEncryption(t *testing.T) {
	key := [16]byte{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}
	p := LEStartEncryption(0x0040, [8]byte{8, 7, 6, 5, 4, 3, 2, 1}, 0x1234, key)
	if len(p) != 28 || p[0] != 0x40 || p[1] != 0 || p[2] != 8 || p[9] != 1 || p[10] != 0x34 || p[11] != 0x12 || p[12] != 1 || p[27] != 16 {
		t.Errorf("% x", p)
	}
}

func TestParseEncryptionChange(t *testing.T) {
	handle, status, on, ok := ParseEncryptionChange(Event{Code: EventEncryptionChange, Parameters: []byte{0, 0x40, 0x00, 1}})
	if !ok || handle != 0x40 || status != 0 || !on {
		t.Fatalf("%x %d %v %v", handle, status, on, ok)
	}
	if _, status, on, ok = ParseEncryptionChange(Event{Code: EventEncryptionChange, Parameters: []byte{0x06, 0x40, 0, 0}}); !ok || status != 6 || on {
		t.Errorf("a refusal: %d %v %v", status, on, ok)
	}
	if _, _, _, ok = ParseEncryptionChange(Event{Code: EventEncryptionChange, Parameters: []byte{0, 0x40, 0}}); ok {
		t.Error("a short event was believed")
	}
	if _, _, _, ok = ParseEncryptionChange(aConnection); ok {
		t.Error("another event was taken for it")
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

func BenchmarkLECreateConnection(b *testing.B) {
	for b.Loop() {
		_ = LECreateConnection(Address{1, 2, 3, 4, 5, 6}, 1)
	}
}

func BenchmarkParseLEConnection(b *testing.B) {
	for b.Loop() {
		_, _, _ = ParseLEConnection(aConnection)
	}
}

func BenchmarkParseDisconnection(b *testing.B) {
	e := Event{Code: EventDisconnectionComplete, Parameters: []byte{0, 0x40, 0x00, 0x13}}
	for b.Loop() {
		_, _, _ = ParseDisconnection(e)
	}
}

func BenchmarkParseCompleted(b *testing.B) {
	e := Event{Code: EventCompletedPackets, Parameters: []byte{2, 0x40, 0, 3, 0, 0x41, 0x00, 1, 0}}
	for b.Loop() {
		_ = ParseCompleted(e)
	}
}

func BenchmarkParseLEBufferSize(b *testing.B) {
	ret := []byte{27, 0, 8}
	for b.Loop() {
		_, _ = ParseLEBufferSize(ret)
	}
}

func BenchmarkDataPacket(b *testing.B) {
	d := Data{Handle: 0x40, First: true, Payload: make([]byte, 27)}
	for b.Loop() {
		_, _ = DataPacket(d)
	}
}

func BenchmarkParseData(b *testing.B) {
	packet := []byte{2, 0x40, 0x20, 3, 0, 9, 8, 7}
	for b.Loop() {
		_, _ = ParseData(packet)
	}
}

func BenchmarkAddressFromText(b *testing.B) {
	for b.Loop() {
		_, _ = AddressFromText("a1:b2:c3:d4:e5:f6")
	}
}

func BenchmarkShowable(b *testing.B) {
	name := []byte("MX Anywhere 2S")
	for b.Loop() {
		_ = showable(name)
	}
}

func BenchmarkParseHeard(b *testing.B) {
	data := []byte{2, 0x01, 0x06, 3, 0x19, 0xc2, 0x03, 6, 0x09, 'M', 'o', 'u', 's', 'e'}
	for b.Loop() {
		_ = ParseHeard(data)
	}
}

func BenchmarkAddressText(b *testing.B) {
	a := Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}
	for b.Loop() {
		_ = a.Text()
	}
}

func BenchmarkLEStartEncryption(b *testing.B) {
	for b.Loop() {
		_ = LEStartEncryption(0x40, [8]byte{}, 0, [16]byte{})
	}
}

func BenchmarkParseEncryptionChange(b *testing.B) {
	e := Event{Code: EventEncryptionChange, Parameters: []byte{0, 0x40, 0x00, 1}}
	for b.Loop() {
		_, _, _, _ = ParseEncryptionChange(e)
	}
}
