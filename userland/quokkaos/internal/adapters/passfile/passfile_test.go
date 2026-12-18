package passfile

import (
	"errors"
	"os"
	"path/filepath"
	"testing"
)

func write(t *testing.T, body string, mode os.FileMode) string {
	t.Helper()
	p := filepath.Join(t.TempDir(), "pw")
	if err := os.WriteFile(p, []byte(body), mode); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(p, mode); err != nil {
		t.Fatal(err)
	}
	return p
}

func TestThePasswordIsTheFirstLine(t *testing.T) {
	pw, err := File{Path: write(t, "s3cret\r\nignored\n", 0o600)}.Password()
	if err != nil || string(pw) != "s3cret" {
		t.Fatalf("%q, %v", pw, err)
	}
}

func TestAnExposedFileIsRefused(t *testing.T) {
	if _, err := (File{Path: write(t, "pw\n", 0o644)}).Password(); !errors.Is(err, ErrExposed) {
		t.Fatalf("a world-readable file gave %v", err)
	}
}

func TestAMissingFileIsAnError(t *testing.T) {
	if _, err := (File{Path: filepath.Join(t.TempDir(), "absent")}).Password(); err == nil {
		t.Fatal("a missing file gave a password")
	}
}
