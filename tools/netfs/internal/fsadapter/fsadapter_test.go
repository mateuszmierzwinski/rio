package fsadapter

import (
	"os"
	"path/filepath"
	"syscall"
	"testing"
)

func open(t *testing.T) (*Dir, string) {
	t.Helper()
	dir := t.TempDir()
	d, err := Open(dir)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { d.Close() })
	return d, dir
}

func TestEscapesAreRefused(t *testing.T) {
	d, dir := open(t)
	outside := t.TempDir()
	if err := os.WriteFile(filepath.Join(outside, "secret"), []byte("s"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(filepath.Join(outside, "secret"), filepath.Join(dir, "link")); err != nil {
		t.Fatal(err)
	}
	for _, p := range []string{"../secret", filepath.Join(outside, "secret"), "link"} {
		if _, err := d.ReadAt(p, 0, 1); err == nil {
			t.Errorf("%s read outside the root", p)
		}
		if _, err := d.WriteAt(p, 0, []byte("x")); err == nil {
			t.Errorf("%s written outside the root", p)
		}
	}
}

func TestNonRegularFilesAreRefused(t *testing.T) {
	d, dir := open(t)
	if err := syscall.Mkfifo(filepath.Join(dir, "fifo"), 0o600); err != nil {
		t.Skip("mkfifo:", err)
	}
	if _, err := d.ReadAt("fifo", 0, 1); err == nil {
		t.Error("a FIFO was opened (it would block the connection)")
	}
	if err := os.Mkdir(filepath.Join(dir, "sub"), 0o755); err != nil {
		t.Fatal(err)
	}
	if _, err := d.WriteAt("sub", 0, []byte("x")); err != syscall.EISDIR {
		t.Errorf("writing a directory: %v", err)
	}
}

func TestRoundTrip(t *testing.T) {
	d, _ := open(t)
	if _, err := d.WriteAt("f", 0, []byte("hello")); err != nil {
		t.Fatal(err)
	}
	b, err := d.ReadAt("f", 1, 10)
	if err != nil || string(b) != "ello" {
		t.Fatalf("%q %v", b, err)
	}
	if err := d.Truncate("f", 2); err != nil {
		t.Fatal(err)
	}
	if fi, _ := d.Stat("f"); fi.Size() != 2 {
		t.Fatalf("size %d", fi.Size())
	}
	if err := d.Rename("f", "g"); err != nil {
		t.Fatal(err)
	}
	if es, _ := d.List("."); len(es) != 1 || es[0].Name() != "g" {
		t.Fatalf("list %v", es)
	}
	if err := d.Remove("g"); err != nil {
		t.Fatal(err)
	}
}

func TestLinksInsideTheRoot(t *testing.T) {
	d, dir := open(t)
	if err := os.WriteFile(filepath.Join(dir, "target"), []byte("t"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("target", filepath.Join(dir, "link")); err != nil {
		t.Fatal(err)
	}
	if got, err := d.Readlink("link"); err != nil || got != "target" {
		t.Fatalf("readlink: %q %v", got, err)
	}
	if b, err := d.ReadAt("link", 0, 1); err != nil || string(b) != "t" {
		t.Fatalf("reading through a link inside the root: %q %v", b, err)
	}
	if _, err := d.Readlink("target"); err == nil {
		t.Fatal("readlink of a file succeeded")
	}
}

func TestChmodStaysInsideTheRoot(t *testing.T) {
	d, dir := open(t)
	if err := os.WriteFile(filepath.Join(dir, "db"), []byte("x"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := d.Chmod("db", 0o600); err != nil {
		t.Fatal(err)
	}
	if fi, err := os.Stat(filepath.Join(dir, "db")); err != nil || fi.Mode().Perm() != 0o600 {
		t.Fatalf("mode after chmod: %v %v", fi.Mode(), err)
	}
	outside := t.TempDir()
	secret := filepath.Join(outside, "secret")
	if err := os.WriteFile(secret, []byte("s"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(secret, filepath.Join(dir, "link")); err != nil {
		t.Fatal(err)
	}
	for _, p := range []string{"../secret", secret, "link"} {
		if err := d.Chmod(p, 0o666); err == nil {
			t.Errorf("%s changed outside the root", p)
		}
	}
	if fi, _ := os.Stat(secret); fi.Mode().Perm() != 0o600 {
		t.Fatalf("the outside file's mode changed: %v", fi.Mode())
	}
}
