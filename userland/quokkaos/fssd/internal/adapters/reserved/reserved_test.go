package reserved

import (
	"errors"
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestCleanRemovesOnlyOldRegularFiles(t *testing.T) {
	share := t.TempDir()
	stage := filepath.Join(share, ".fssd", "stage")
	tmp := filepath.Join(share, ".fssd", "tmp")
	_ = os.MkdirAll(stage, 0o700)
	_ = os.MkdirAll(tmp, 0o700)
	old := time.Now().Add(-48 * time.Hour)
	for _, p := range []string{filepath.Join(stage, "old"), filepath.Join(tmp, "old")} {
		_ = os.WriteFile(p, []byte("x"), 0o600)
		_ = os.Chtimes(p, old, old)
	}
	_ = os.WriteFile(filepath.Join(stage, "fresh"), []byte("x"), 0o600)
	outside := filepath.Join(t.TempDir(), "victim")
	_ = os.WriteFile(outside, []byte("x"), 0o600)
	_ = os.Chtimes(outside, old, old)
	_ = os.Symlink(outside, filepath.Join(stage, "link"))
	n, err := New().Clean(share, time.Now().Add(-24*time.Hour))
	if err != nil || n != 2 {
		t.Fatalf("removed %d, %v", n, err)
	}
	if _, err := os.Stat(filepath.Join(stage, "fresh")); err != nil {
		t.Fatal("fresh file removed")
	}
	if _, err := os.Stat(outside); err != nil {
		t.Fatal("a link was followed")
	}
}

func TestCleanMissingAndLinkedAreas(t *testing.T) {
	if n, err := New().Clean(t.TempDir(), time.Now()); n != 0 || err != nil {
		t.Fatal("missing area")
	}
	share := t.TempDir()
	_ = os.MkdirAll(filepath.Join(share, ".fssd"), 0o700)
	_ = os.Symlink(t.TempDir(), filepath.Join(share, ".fssd", "stage"))
	if _, err := New().Clean(share, time.Now()); !errors.Is(err, ErrNotDir) {
		t.Fatalf("linked stage entered: %v", err)
	}
}
