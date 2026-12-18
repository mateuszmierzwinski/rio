package coretest

import (
	"errors"
	"io"
	"os"
	"syscall"
	"testing"
)

func TestMemFSFilesAndLinks(t *testing.T) {
	m := NewMemFS()
	m.WriteFile("/a/b.txt", "hi\n", 0o644)
	if err := m.Symlink("b.txt", "/a/l"); err != nil {
		t.Fatal(err)
	}
	r, err := m.Open("/a/l")
	if err != nil {
		t.Fatal(err)
	}
	data, _ := io.ReadAll(r)
	if string(data) != "hi\n" {
		t.Fatalf("%q", data)
	}
	if fi, err := m.Lstat("/a/l"); err != nil || fi.Mode()&os.ModeSymlink == 0 {
		t.Fatal("Lstat followed the link")
	}
	w, _ := m.OpenFile("/a/b.txt", os.O_WRONLY|os.O_APPEND, 0)
	_, _ = w.Write([]byte("more\n"))
	if m.Content("/a/b.txt") != "hi\nmore\n" {
		t.Fatalf("%q", m.Content("/a/b.txt"))
	}
}

func TestMemFSRefusals(t *testing.T) {
	m := NewMemFS()
	m.WriteFile("/d/f", "", 0o644)
	if err := m.Remove("/d"); !errors.Is(err, syscall.ENOTEMPTY) {
		t.Errorf("remove a full directory: %v", err)
	}
	if _, err := m.Open("/nope"); !errors.Is(err, syscall.ENOENT) {
		t.Errorf("open a missing file: %v", err)
	}
	if err := m.Mkdir("/x/y", 0o755); !errors.Is(err, syscall.ENOENT) {
		t.Errorf("mkdir without a parent: %v", err)
	}
	if _, err := m.OpenFile("/d/f", os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o644); !errors.Is(err, syscall.EEXIST) {
		t.Errorf("O_EXCL: %v", err)
	}
	_ = m.Symlink("/loop", "/loop")
	if _, err := m.Stat("/loop"); !errors.Is(err, syscall.ELOOP) {
		t.Errorf("a loop: %v", err)
	}
}

func TestMemFSRenameMovesTheTree(t *testing.T) {
	m := NewMemFS()
	m.WriteFile("/a/x/f", "1", 0o644)
	if err := m.Rename("/a", "/b"); err != nil || m.Content("/b/x/f") != "1" || m.Exists("/a/x/f") {
		t.Fatalf("%v", err)
	}
	m.Cwd = "/b"
	if m.Content("x/f") != "1" {
		t.Fatal("a relative path")
	}
}

func TestReadingADirectoryIsEISDIR(t *testing.T) {
	m := NewMemFS()
	r, err := m.Open("/tmp")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := r.Read(make([]byte, 4)); !errors.Is(err, syscall.EISDIR) {
		t.Fatalf("%v", err)
	}
}

func TestAWriteWithoutAppendOverwritesFromTheStart(t *testing.T) {
	m := NewMemFS()
	m.WriteFile("/f", "abcdef", 0o644)
	w, _ := m.OpenFile("/f", os.O_WRONLY, 0)
	_, _ = w.Write([]byte("XY"))
	_, _ = w.Write([]byte("Z"))
	if m.Content("/f") != "XYZdef" {
		t.Fatalf("%q", m.Content("/f"))
	}
}

func TestExclusiveCreateRefusesADanglingLink(t *testing.T) {
	m := NewMemFS()
	_ = m.Symlink("/nowhere", "/l")
	if _, err := m.OpenFile("/l", os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600); !errors.Is(err, syscall.EEXIST) || m.Exists("/nowhere") {
		t.Fatalf("%v", err)
	}
}
