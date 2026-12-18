package coreos

import (
	"context"
	"errors"
	"os"
	"path/filepath"
	"syscall"
	"testing"
	"time"
)

// The real kernel answers: the adapter's thin wrappers, against the host's
// (or, cross-built, the board's) file system in a temporary directory.
func TestFSOnTheRealKernel(t *testing.T) {
	dir, f := t.TempDir(), NewFS()
	p := filepath.Join(dir, "f")
	w, err := f.OpenFile(p, os.O_WRONLY|os.O_CREATE, 0o600)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = w.Write([]byte("hi"))
	_ = w.Close()
	if fi, err := f.Stat(p); err != nil || fi.Size() != 2 {
		t.Fatalf("%v %v", fi, err)
	}
	if err := f.Symlink("f", filepath.Join(dir, "l")); err != nil {
		t.Fatal(err)
	}
	if target, err := f.Readlink(filepath.Join(dir, "l")); err != nil || target != "f" {
		t.Fatalf("%q %v", target, err)
	}
	if st, err := f.Statfs(dir); err != nil || st.Total == 0 || st.BlockSize <= 0 {
		t.Fatalf("%+v %v", st, err)
	}
	if _, err := f.Statfs(filepath.Join(dir, "missing")); !errors.Is(err, syscall.ENOENT) {
		t.Fatalf("statfs of nothing: %v", err)
	}
}

func TestSystemOnTheRealKernel(t *testing.T) {
	s := NewSystem()
	if u, err := s.Uname(); err != nil || u.Sysname == "" || u.Machine == "" {
		t.Fatalf("%+v %v", u, err)
	}
	if s.NumCPU() < 1 || s.IDs().UID < 0 {
		t.Fatal("ids or CPUs")
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if s.Sleep(ctx, time.Hour) || !s.Sleep(context.Background(), time.Millisecond) {
		t.Fatal("Sleep")
	}
	if os.Geteuid() != 0 {
		if err := s.SetHostname("x"); !errors.Is(err, syscall.EPERM) {
			t.Fatalf("sethostname without the right: %v", err)
		}
	}
}

func TestTTYName(t *testing.T) {
	for rdev, want := range map[uint64]string{136<<8 | 3: "/dev/pts/3", 4<<8 | 1: "/dev/tty1", 5 << 8: "/dev/console", 1 << 8: "/dev/tty"} {
		if got := ttyName(rdev); got != want {
			t.Errorf("%x: %s, want %s", rdev, got, want)
		}
	}
}

func TestCString(t *testing.T) {
	if cString([]int8{'a', 'b', 0, 'c'}) != "ab" || cString([]int8{'x'}) != "x" {
		t.Fatal("cString")
	}
}

func BenchmarkTTYName(b *testing.B) {
	for b.Loop() {
		ttyName(136<<8 | 3)
	}
}

func BenchmarkCString(b *testing.B) {
	s := []int8{'q', 'u', 'o', 'k', 'k', 'a', 0}
	for b.Loop() {
		cString(s)
	}
}

// TestRedirectOutputRefusesAnUnopenablePath: a path that cannot be opened
// fails before descriptors 1 and 2 are touched (the success path would
// redirect the test's own output, so it is proved on the board by nohup).
func TestRedirectOutputRefusesAnUnopenablePath(t *testing.T) {
	err := NewSystem().RedirectOutput(filepath.Join(t.TempDir(), "no", "nohup.out"))
	var pe *os.PathError
	if !errors.As(err, &pe) || !errors.Is(err, syscall.ENOENT) {
		t.Fatalf("got %v", err)
	}
}
