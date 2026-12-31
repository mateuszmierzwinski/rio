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

func BenchmarkParsePacket(b *testing.B) {
	raw := []byte{packetCame, 0x01, 0x88}
	for b.Loop() {
		parsePacket(raw)
	}
}
