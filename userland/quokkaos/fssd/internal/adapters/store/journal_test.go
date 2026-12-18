package store

import (
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

func TestJournalRoundTrip(t *testing.T) {
	dir := t.TempDir()
	j, err := OpenJournal(dir)
	if err != nil {
		t.Fatal(err)
	}
	if r, err := j.Load(); err != nil || r != nil {
		t.Fatal("empty journal")
	}
	if err := j.Save([]uploads.Record{{ID: "a", Size: 9, Received: []uint64{5}}}); err != nil {
		t.Fatal(err)
	}
	r, err := j.Load()
	if err != nil || len(r) != 1 || r[0].Received[0] != 5 {
		t.Fatalf("%+v %v", r, err)
	}
	_ = os.WriteFile(filepath.Join(dir, journalFile), []byte("["), 0o600)
	if _, err := j.Load(); !errors.Is(err, ErrCorrupt) {
		t.Fatal("corrupt")
	}
}
