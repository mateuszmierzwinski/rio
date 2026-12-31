package btstate

import (
	"errors"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

var t0 = time.Unix(1000, 0)

// named is an advertisement from address `last` with this name and signal.
func named(last byte, name string, rssi int8) hci.Advertisement {
	data := append([]byte{byte(1 + len(name)), 0x09}, name...)
	return hci.Advertisement{Address: hci.Address{1, 2, 3, 4, 5, last}, AddressKind: 1, Data: data, RSSI: rssi}
}

func TestNoteKeepsWhatItLearned(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "Mouse", -60), t0)
	table.Note(hci.Advertisement{Address: hci.Address{1, 2, 3, 4, 5, 1}, AddressKind: 1, RSSI: -40}, t0.Add(time.Second))
	d, ok := table.Find(hci.Address{1, 2, 3, 4, 5, 1})
	if !ok || d.Name != "Mouse" || d.RSSI != -40 || !d.Seen.Equal(t0.Add(time.Second)) {
		t.Errorf("%+v %v", d, ok)
	}
	if _, ok = table.Find(hci.Address{9}); ok {
		t.Error("a device never heard was found")
	}
}

func TestTheTableIsBounded(t *testing.T) {
	table := NewTable()
	for i := range 1000 {
		ad := named(0, "x", -50)
		ad.Address = hci.Address{byte(i), byte(i >> 8), 7}
		table.Note(ad, t0.Add(time.Duration(i)*time.Second))
	}
	if len(table.devices) != MostDevices {
		t.Fatalf("%d devices", len(table.devices))
	}
	if _, ok := table.Find(hci.Address{0, 0, 7}); ok {
		t.Error("the first heard is still there")
	}
	if _, ok := table.Find(hci.Address{byte(999 & 0xff), byte(999 >> 8), 7}); !ok {
		t.Error("the last heard is not there")
	}
}

func TestMarkPaired(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "Mouse", -60), t0)
	table.MarkPaired(hci.Address{1, 2, 3, 4, 5, 1}, true)
	table.MarkPaired(hci.Address{7}, true) // not heard: nothing to mark
	if d, _ := table.Find(hci.Address{1, 2, 3, 4, 5, 1}); !d.Paired || len(table.devices) != 1 {
		t.Errorf("%+v, %d device(s)", d, len(table.devices))
	}
	s := Status{Devices: table.Listed()}
	if !strings.Contains(s.Text(), " -60 2 Mouse\n") {
		t.Errorf("%q", s.Text())
	}
}

func TestPairedSince(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "old mouse", -60), t0)
	table.Note(named(2, "mouse", -60), t0.Add(time.Minute))
	table.Note(named(3, "in use", -60), t0.Add(time.Minute))
	table.Note(named(4, "a stranger", -60), t0.Add(time.Minute))
	for _, last := range []byte{1, 2, 3} {
		table.MarkPaired(hci.Address{1, 2, 3, 4, 5, last}, true)
	}
	table.MarkConnected(hci.Address{1, 2, 3, 4, 5, 3}, true)
	table.MarkConnected(hci.Address{9}, true) // not heard: nothing to mark
	got := table.PairedSince(t0.Add(30 * time.Second))
	if len(got) != 1 || got[0].Name != "mouse" {
		t.Errorf("%+v", got)
	}
	if d, _ := table.Find(hci.Address{1, 2, 3, 4, 5, 3}); !d.Connected {
		t.Error("the one in use is not marked so")
	}
}

func TestForget(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "old", -60), t0)
	table.Note(named(2, "kept", -60), t0)
	table.Note(named(3, "new", -60), t0.Add(time.Minute))
	table.devices[hci.Address{1, 2, 3, 4, 5, 2}].Connected = true
	table.Forget(t0.Add(30 * time.Second))
	if len(table.devices) != 2 {
		t.Errorf("%d left", len(table.devices))
	}
	if _, ok := table.Find(hci.Address{1, 2, 3, 4, 5, 1}); ok {
		t.Error("the stale one is still there")
	}
}

func TestListed(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "far", -90), t0)
	table.Note(named(2, "near", -30), t0)
	table.Note(hci.Advertisement{Address: hci.Address{9}, RSSI: -10}, t0) // nameless: not for a menu
	table.Note(named(3, "near too", -30), t0)
	got := table.Listed()
	if len(got) != 3 || got[0].Name != "near" || got[1].Name != "near too" || got[2].Name != "far" {
		t.Errorf("%+v", got)
	}
	for i := range 40 {
		table.Note(named(byte(100+i), "crowd", -50), t0)
	}
	if got = table.Listed(); len(got) != MostListed {
		t.Errorf("%d listed", len(got))
	}
}

func TestStatusText(t *testing.T) {
	s := Status{Present: true, Enabled: true, Address: hci.Address{6, 5, 4, 3, 2, 1}, Note: "connected\nto a mouse",
		Devices: []Device{{Address: hci.Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}, AddressKind: 1, Name: "MX Anywhere 2S", Appearance: 0x03c2, RSSI: -55, Connected: true}}}
	want := "present 1\nenabled 1\naddress 01:02:03:04:05:06\nnote connected to a mouse\ndevice a1:b2:c3:d4:e5:f6 1 962 -55 1 MX Anywhere 2S\n"
	if got := s.Text(); got != want {
		t.Errorf("%q", got)
	}
	if got := (Status{}).Text(); got != "present 0\nenabled 0\naddress 00:00:00:00:00:00\n" {
		t.Errorf("nothing there: %q", got)
	}
}

// A name cannot add a line of its own to the status, whatever it holds.
func TestANameCannotForgeALine(t *testing.T) {
	s := Status{Devices: []Device{{Name: "x\ndevice 00:00:00:00:00:00 0 0 0 1 forged"}}}
	if lines := strings.Count(s.Text(), "\n"); lines != 4 {
		t.Errorf("%d lines: %q", lines, s.Text())
	}
}

func TestFlagAndOneLine(t *testing.T) {
	if flag(true) != 1 || flag(false) != 0 {
		t.Error("flag")
	}
	if got := oneLine("a\r\nb"); got != "a  b" {
		t.Errorf("%q", got)
	}
}

func TestParseCommand(t *testing.T) {
	if c, err := ParseCommand("enable\n"); err != nil || c.Verb != VerbEnable {
		t.Errorf("%+v %v", c, err)
	}
	if c, err := ParseCommand("  disable "); err != nil || c.Verb != VerbDisable {
		t.Errorf("%+v %v", c, err)
	}
	c, err := ParseCommand("connect a1:b2:c3:d4:e5:f6")
	if err != nil || c.Verb != VerbConnect || c.Address != (hci.Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}) {
		t.Errorf("%+v %v", c, err)
	}
	for _, bad := range []string{"", "enable now", "connect", "connect mouse", "connect a1:b2:c3:d4:e5:f6 x", "forget a1:b2:c3:d4:e5:f6", "ENABLE"} {
		if _, err := ParseCommand(bad); !errors.Is(err, ErrNotACommand) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func BenchmarkNewTable(b *testing.B) {
	for b.Loop() {
		_ = NewTable()
	}
}

func BenchmarkFlag(b *testing.B) {
	for b.Loop() {
		_ = flag(true)
	}
}

func BenchmarkOneLine(b *testing.B) {
	for b.Loop() {
		_ = oneLine("a name\nwith a line")
	}
}

func BenchmarkParseCommand(b *testing.B) {
	for b.Loop() {
		_, _ = ParseCommand("connect a1:b2:c3:d4:e5:f6")
	}
}

func TestASearchIsACommandAndIsSaidInTheStatus(t *testing.T) {
	if c, err := ParseCommand("search\n"); err != nil || c.Verb != VerbSearch {
		t.Errorf("%+v %v", c, err)
	}
	if _, err := ParseCommand("search everything"); !errors.Is(err, ErrNotACommand) {
		t.Errorf("a search with words after it: %v", err)
	}
	got := Status{Present: true, Enabled: true, Searching: true}.Text()
	if got != "present 1\nenabled 1\naddress 00:00:00:00:00:00\nsearching 1\n" {
		t.Errorf("%q", got)
	}
}

func TestClearBeginsTheListAgainButKeepsWhatIsInUse(t *testing.T) {
	table := NewTable()
	table.Note(named(1, "mouse", -40), t0)
	table.Note(named(2, "other", -50), t0)
	table.MarkConnected(hci.Address{1, 2, 3, 4, 5, 1}, true)
	table.Clear()
	if got := table.Listed(); len(got) != 1 || got[0].Name != "mouse" {
		t.Errorf("%+v", got)
	}
}

func BenchmarkClear(b *testing.B) {
	table := NewTable()
	for b.Loop() {
		table.Note(named(1, "mouse", -40), t0)
		table.Clear()
	}
}
