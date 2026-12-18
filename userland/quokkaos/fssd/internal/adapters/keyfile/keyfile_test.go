package keyfile

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"testing"
)

func TestCreateThenLoadSameKey(t *testing.T) {
	p := filepath.Join(t.TempDir(), "seal.key")
	k1, err := LoadOrCreate(p)
	if err != nil || len(k1) != 32 {
		t.Fatalf("create: %v", err)
	}
	st, _ := os.Stat(p)
	if st.Mode().Perm() != fileMode {
		t.Fatalf("mode %v", st.Mode().Perm())
	}
	k2, err := LoadOrCreate(p)
	if err != nil || !bytes.Equal(k1, k2) {
		t.Fatal("reload gave another key")
	}
}

func TestLooseModeTightened(t *testing.T) {
	p := filepath.Join(t.TempDir(), "seal.key")
	_, _ = LoadOrCreate(p)
	_ = os.Chmod(p, 0o644)
	if _, err := LoadOrCreate(p); err != nil {
		t.Fatal(err)
	}
	st, _ := os.Stat(p)
	if st.Mode().Perm() != fileMode {
		t.Fatal("mode not tightened")
	}
}

func TestBadKeyRefused(t *testing.T) {
	p := filepath.Join(t.TempDir(), "seal.key")
	_ = os.WriteFile(p, []byte("abcd\n"), 0o600)
	if _, err := LoadOrCreate(p); !errors.Is(err, ErrKey) {
		t.Fatalf("err = %v", err)
	}
	if _, err := LoadOrCreate(filepath.Join(t.TempDir(), "no", "k")); !errors.Is(err, ErrKey) {
		t.Fatalf("missing dir err = %v", err)
	}
}
