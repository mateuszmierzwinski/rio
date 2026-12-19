package debugger

import (
	"errors"
	"strings"
	"testing"
)

var errFull = errors.New("full")

// shortWriter fails once it has taken room bytes.
type shortWriter struct{ room int }

func (w *shortWriter) Write(p []byte) (int, error) {
	if w.room -= len(p); w.room < 0 {
		return 0, errFull
	}
	return len(p), nil
}

var sampleDump = Dump{
	Entry: Entry{Reason: "break-in", Records: []Record{{Line: "hart=4"}}},
	Answers: []Answer{
		{Command: "bt", Records: []Record{{Line: "bt n=0"}}},
		{Command: "x", RC: 127, Records: []Record{{Line: "error=unknown-command"}}},
	},
}

func TestWriteDump(t *testing.T) {
	var b strings.Builder
	want := "stopped: break-in\nhart=4\nkdl> bt\nbt n=0\nkdl> x\nerror=unknown-command\n(rc 127)\n"
	if err := WriteDump(&b, sampleDump); err != nil || b.String() != want {
		t.Errorf("%v: %q", err, b.String())
	}
	for _, room := range []int{0, 30} {
		if err := WriteDump(&shortWriter{room}, sampleDump); !errors.Is(err, errFull) {
			t.Errorf("room %d: %v", room, err)
		}
	}
}

func TestWriteEntryAlreadyThere(t *testing.T) {
	var b strings.Builder
	if err := WriteEntry(&b, Entry{AlreadyThere: true}); err != nil || !strings.Contains(b.String(), "already") {
		t.Errorf("%v: %q", err, b.String())
	}
}

func TestWriteJSON(t *testing.T) {
	var b strings.Builder
	if err := WriteJSON(&b, sampleDump); err != nil || !strings.Contains(b.String(), `"rc": 127`) {
		t.Errorf("%v: %q", err, b.String())
	}
}
