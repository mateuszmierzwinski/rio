package areafiles

import (
	"crypto/sha256"
	"os"
	"path/filepath"
	"testing"
)

func write(t *testing.T, path, text string) {
	t.Helper()
	if err := os.WriteFile(path, []byte(text), 0o600); err != nil {
		t.Fatal(err)
	}
}

func TestDirReadsConfFilesInOrder(t *testing.T) {
	dir := t.TempDir()
	write(t, filepath.Join(dir, "50-app.conf"), "area b size=4K rw=/b\n")
	write(t, filepath.Join(dir, "00-core.conf"), "# core\narea a size=4K rw=/a\n")
	write(t, filepath.Join(dir, "notes.txt"), "area x size=4K rw=/x\n")
	lines, err := NewDir(dir).Lines()
	if err != nil || len(lines) != 3 || lines[1].Text != "area a size=4K rw=/a" || lines[1].Number != 2 ||
		lines[2].File != "50-app.conf" {
		t.Fatalf("%+v, %v", lines, err)
	}
}

func TestDirWithNothingHasNoLines(t *testing.T) {
	lines, err := NewDir(filepath.Join(t.TempDir(), "absent")).Lines()
	if err != nil || len(lines) != 0 {
		t.Errorf("%v, %v", lines, err)
	}
}

func TestHashIsTheFilesSHA256(t *testing.T) {
	path := filepath.Join(t.TempDir(), "prog")
	write(t, path, "a program")
	sum, err := NewHasher().Hash(path)
	if err != nil || sum != sha256.Sum256([]byte("a program")) {
		t.Errorf("%x, %v", sum, err)
	}
	if _, err := NewHasher().Hash(path + ".missing"); err == nil {
		t.Error("hashed a missing file")
	}
}

func TestPolicyWritesALine(t *testing.T) {
	path := filepath.Join(t.TempDir(), "policy")
	write(t, path, "")
	if err := NewPolicy(path).Write("drop a"); err != nil {
		t.Fatal(err)
	}
	if got, _ := os.ReadFile(path); string(got) != "drop a\n" {
		t.Errorf("%q", got)
	}
	if err := NewPolicy(path + ".missing").Write("drop a"); err == nil {
		t.Error("wrote to nothing")
	}
}
