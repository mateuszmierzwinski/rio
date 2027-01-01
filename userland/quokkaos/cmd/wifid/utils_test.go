package main

import (
	"fmt"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
)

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

func TestParseSettingsOffAndRevision(t *testing.T) {
	s := parseSettings("network=Home\nwifi = off\nrevision=7\n")
	if !s.off || s.revision != "7" || s.network != "Home" {
		t.Fatalf("%+v", s)
	}
	if s := parseSettings("wifi=on\n"); s.off {
		t.Fatal("on taken for off")
	}
}

func TestPlainName(t *testing.T) {
	for _, bad := range []string{"", "a\nstate=joined", "tab\there", "del\x7f", "nul\x00"} {
		if plainName(bad) {
			t.Errorf("%q taken for a plain name", bad)
		}
	}
	if !plainName("Home net 5G") || !plainName("caf\xc3\xa9") {
		t.Fatal("a plain name refused")
	}
}

func BenchmarkPlainName(b *testing.B) {
	for b.Loop() {
		plainName("Home net 5G")
	}
}

func TestListedNamesEachNetworkOnceAndNoneThatBreaksALine(t *testing.T) {
	nets := []aicfmac.Network{{SSID: "a", RSSI: -40, MHz: 5220, Security: aicfmac.WPA2}, {SSID: "a", RSSI: -60, MHz: 2437},
		{SSID: ""}, {SSID: "x\nadapter=no"}, {SSID: "b", RSSI: -70, MHz: 2412, Security: aicfmac.Open}}
	out := listed(nets, func(ssid string) bool { return ssid == "a" })
	if len(out) != 2 || out[0] != (heardNetwork{name: "a", signal: -40, channel: 44, security: "WPA2", known: true}) || out[1].name != "b" || out[1].known {
		t.Fatalf("%+v", out)
	}
	many := make([]aicfmac.Network, 0, 40)
	for i := range 40 {
		many = append(many, aicfmac.Network{SSID: string(rune('A' + i))})
	}
	if got := listed(many, func(string) bool { return false }); len(got) != maxListed {
		t.Fatalf("%d listed", len(got))
	}
}

func BenchmarkListed(b *testing.B) {
	nets := []aicfmac.Network{{SSID: "a"}, {SSID: "b"}, {SSID: "a"}}
	for b.Loop() {
		listed(nets, func(string) bool { return true })
	}
}

func TestFormatStatus(t *testing.T) {
	got := formatStatus(status{adapter: true, state: stateJoined, network: "Home net", channel: 44, signal: -56, address: "02:00:00:00:00:09",
		firmware: "fw\n1", heard: []heardNetwork{{name: "Home net", signal: -56, channel: 44, security: "WPA2", known: true}, {name: "b c", signal: -80, channel: 1, security: "open"}}})
	want := "adapter=yes\nwifi=on\nstate=joined\nnetwork=Home net\nchannel=44\nsignal=-56\naddress=02:00:00:00:00:09\nfirmware=fw1\n" +
		"net=-56 44 WPA2 1 Home net\nnet=-80 1 open 0 b c\n"
	if got != want {
		t.Fatalf("%q", got)
	}
	if got := formatStatus(status{off: true, state: stateNoAdapter, network: "bad\nname"}); got != "adapter=no\nwifi=off\nstate=no-adapter\n" {
		t.Fatalf("%q", got)
	}
}

func BenchmarkFormatStatus(b *testing.B) {
	s := status{adapter: true, state: stateIdle, heard: []heardNetwork{{name: "a"}}}
	for b.Loop() {
		formatStatus(s)
	}
}

func TestStateOfAFault(t *testing.T) {
	if stateOf(fmt.Errorf("%w (x)", errWrongPassword)) != stateKeyRefused || stateOf(errNoAdapter) != stateNoAdapter || stateOf(errDropped) != stateFault {
		t.Fatal("states")
	}
	if !waitsForAnotherWish(errNoKey) || !waitsForAnotherWish(errNotWPA2) || waitsForAnotherWish(errNotHeard) || waitsForAnotherWish(nil) {
		t.Fatal("which faults wait")
	}
}

func BenchmarkStateOf(b *testing.B) {
	for b.Loop() {
		stateOf(errRefused)
	}
}

func BenchmarkWaitsForAnotherWish(b *testing.B) {
	for b.Loop() {
		waitsForAnotherWish(errRefused)
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		printable('a')
	}
}

func TestTheFileDesk(t *testing.T) {
	dir := t.TempDir()
	conf := filepath.Join(dir, "wifi.conf")
	d := &fileDesk{settingsPath: conf, dir: filepath.Join(dir, "run")}
	if s := d.Settings(); s.network != "" || d.Changed() || d.ScanAsked() {
		t.Fatalf("no file: %+v", s)
	}
	if err := os.WriteFile(conf, []byte("network=Home\nrevision=1\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if !d.Changed() || d.Settings().network != "Home" || d.Changed() {
		t.Fatal("a written file is a change, once read it is not")
	}
	_ = os.WriteFile(conf, []byte("network=Home\nrevision=2\n"), 0o600)
	if !d.Changed() {
		t.Fatal("the same wish written again with another revision is a change")
	}
	d.Post(status{state: stateIdle})
	if text, err := os.ReadFile(filepath.Join(dir, "run", "status")); err != nil || string(text) != "adapter=no\nwifi=on\nstate=idle\n" {
		t.Fatalf("%q %v", text, err)
	}
	_ = os.WriteFile(filepath.Join(dir, "run", "scan"), nil, 0o600)
	if !d.ScanAsked() || d.ScanAsked() {
		t.Fatal("a scan is asked for once")
	}
}

func TestWhatTheKernelIsToldOfSharing(t *testing.T) {
	cases := map[string]string{
		"sharing=on\ninput=eth0\noutputs=wlan0\n":           "from eth0 to wlan0",
		"sharing=on\ninput=eth0\noutputs=wlan0,eth1\n":      "from eth0 to wlan0,eth1",
		"sharing=off\ninput=eth0\noutputs=wlan0\n":          "off",
		"sharing=on\ninput=eth0\n":                          "off",
		"sharing=on\ninput=eth0; rm -rf /\noutputs=wlan0\n": "off",
		"sharing=on\ninput=eth0\noutputs=wlan0 off\n":       "off",
		"sharing=on\ninput=a,b\noutputs=wlan0\n":            "off",
		"sharing=on\ninput=eth0\ninput=eth1\noutputs=w\n":   "from eth0 to w",
		"": "off",
	}
	for conf, want := range cases {
		if got := sharingWord(conf); got != want {
			t.Errorf("%q: %q, wanted %q", conf, got, want)
		}
	}
}

func BenchmarkSharingWord(b *testing.B) {
	for b.Loop() {
		sharingWord("sharing=on\ninput=eth0\noutputs=wlan0\n")
	}
}
