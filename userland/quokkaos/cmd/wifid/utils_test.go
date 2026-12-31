package main

import "testing"

func TestParsePacket(t *testing.T) {
	if p, ok := parsePacket([]byte{packetBytes, 7, 8}); !ok || p.kind != packetBytes || len(p.bytes) != 2 || p.bytes[1] != 8 {
		t.Fatalf("a transfer: %+v %v", p, ok)
	}
	if p, ok := parsePacket([]byte{packetCame, 0x01, 0x88}); !ok || p.product != productRunning {
		t.Fatalf("an arrival: %+v %v", p, ok)
	}
	if p, ok := parsePacket([]byte{packetWent}); !ok || p.kind != packetWent {
		t.Fatalf("a leaving: %+v %v", p, ok)
	}
	for _, raw := range [][]byte{nil, {packetCame, 1}, {9, 9}} {
		if _, ok := parsePacket(raw); ok {
			t.Errorf("% x taken for a packet", raw)
		}
	}
}

func TestDisplayName(t *testing.T) {
	if displayName("") != "(hidden)" || displayName("net") != "net" {
		t.Fatal("names")
	}
}

func BenchmarkDisplayName(b *testing.B) {
	for b.Loop() {
		displayName("net")
	}
}

func TestParseSettings(t *testing.T) {
	s := parseSettings("# the board's Wi-Fi\nnetwork=Home net 5G\r\naddress = keep\nother=1\nnothing here\n")
	if s.network != "Home net 5G" || !s.keepAddress || s.only != anyBand {
		t.Fatalf("%+v", s)
	}
	if s := parseSettings("address=dhcp\n#network=x\n"); s.network != "" || s.keepAddress {
		t.Fatalf("%+v", s)
	}
	if parseSettings("band=5").only != only5G || parseSettings("band = 2.4\n").only != only2G4 || parseBand("6") != anyBand {
		t.Fatal("bands")
	}
	if s := parseSettings(""); s.network != "" {
		t.Fatalf("%+v", s)
	}
}

func BenchmarkParseSettings(b *testing.B) {
	for b.Loop() {
		parseSettings("network=Home net\naddress=keep\n")
	}
}

func TestFirmwareText(t *testing.T) {
	u := append([]byte{7, 0, 0x13, 0}, []byte("ab\nc\x01d\x00 tail")...)
	if !isFirmwareText(u) || firmwareText(u) != "ab cd" {
		t.Fatalf("%q", firmwareText(u))
	}
	long := []byte{200, 0, 0x93, 0, 'x'}
	if firmwareText(long) != "x" {
		t.Fatalf("a length past the transfer: %q", firmwareText(long))
	}
	if isFirmwareText([]byte{1, 0, 0x11, 0}) || firmwareText([]byte{1}) != "" {
		t.Fatal("a message taken for text")
	}
}

func BenchmarkFirmwareText(b *testing.B) {
	u := append([]byte{7, 0, 0x13, 0}, []byte("a line of it")...)
	for b.Loop() {
		firmwareText(u)
	}
}

func BenchmarkParsePacket(b *testing.B) {
	raw := []byte{packetCame, 0x01, 0x88}
	for b.Loop() {
		parsePacket(raw)
	}
}
