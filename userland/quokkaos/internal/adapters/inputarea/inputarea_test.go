package inputarea

import (
	"encoding/binary"
	"os"
	"path/filepath"
	"testing"
)

// area is a file shaped as the ring, displayd's header written when ready.
func area(t *testing.T, ready bool) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "input")
	b := make([]byte, areaBytes)
	if ready {
		binary.LittleEndian.PutUint32(b, magic)
	}
	if err := os.WriteFile(path, b, 0o600); err != nil {
		t.Fatal(err)
	}
	return path
}

func open(t *testing.T, path string) *ring {
	t.Helper()
	s, err := Open(path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = s.Close() })
	return s.(*ring)
}

func TestEventsGoInAsDisplaydReadsThem(t *testing.T) {
	r := open(t, area(t, true))
	r.Pointer(300, 200, 1)
	r.Key(0xff08, true)
	if w := binary.LittleEndian.Uint32(r.mem[offWritten:]); w != 2 {
		t.Fatalf("written %d", w)
	}
	ev := func(i, f int) uint32 { return binary.LittleEndian.Uint32(r.mem[offEvents+i*eventBytes+4*f:]) }
	if ev(0, 0) != kindPointer || ev(0, 1) != 300 || ev(0, 2) != 200 || ev(0, 3) != 1 {
		t.Errorf("pointer %d %d %d %d", ev(0, 0), ev(0, 1), ev(0, 2), ev(0, 3))
	}
	if ev(1, 0) != kindKey || ev(1, 4) != 0xff08 || ev(1, 5) != 1 || binary.LittleEndian.Uint32(r.mem[offWake:]) != 2 {
		t.Errorf("key %d %#x %d", ev(1, 0), ev(1, 4), ev(1, 5))
	}
}

// Before displayd has set the ring up, and when it is full, events are dropped.
func TestEventsAreDroppedRatherThanWaitedFor(t *testing.T) {
	r := open(t, area(t, false))
	r.Key('a', true)
	if binary.LittleEndian.Uint32(r.mem[offWritten:]) != 0 {
		t.Error("wrote into a ring nobody set up")
	}
	r = open(t, area(t, true))
	for i := 0; i < events+10; i++ {
		r.Pointer(i, i, 0)
	}
	if w := binary.LittleEndian.Uint32(r.mem[offWritten:]); w != events {
		t.Errorf("written %d past a full ring", w)
	}
}

func TestOpenRefusesWhatIsNotThere(t *testing.T) {
	if _, err := Open(filepath.Join(t.TempDir(), "absent")); err == nil {
		t.Error("opened nothing")
	}
}
