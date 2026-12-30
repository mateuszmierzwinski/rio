package main

import (
	"bytes"
	"context"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"testing"
	"time"

	"golang.org/x/sys/unix"
)

func TestDirFirmware(t *testing.T) {
	dir := t.TempDir()
	if err := os.MkdirAll(filepath.Join(dir, "rtl_bt"), 0o750); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "rtl_bt", "patch.bin"), []byte("patch"), 0o600); err != nil {
		t.Fatal(err)
	}
	fw := dirFirmware{dir: dir}
	if data, err := fw.Read("rtl_bt/patch.bin"); err != nil || string(data) != "patch" {
		t.Errorf("%q, %v", data, err)
	}
	if _, err := fw.Read("rtl_bt/absent.bin"); !errors.Is(err, fs.ErrNotExist) {
		t.Errorf("absent: %v", err)
	}
	for _, name := range []string{"", "../secret", "rtl_bt/../../secret", "/etc/passwd", "a\x00b"} {
		if _, err := fw.Read(name); !errors.Is(err, errOutsideDirectory) {
			t.Errorf("%q: %v", name, err)
		}
	}
}

func TestOpenDeviceThatIsNotThere(t *testing.T) {
	if _, err := openDevice(filepath.Join(t.TempDir(), "none")); !errors.Is(err, fs.ErrNotExist) {
		t.Errorf("%v", err)
	}
}

func TestPatchedNote(t *testing.T) {
	if patchedNote(identity{}) != "" || patchedNote(identity{Chip: "RTL8761B"}) != ", a RTL8761B with its patch loaded" {
		t.Error("the note about the patch")
	}
}

// A named pipe stands in for the device: opened the same way, it answers a
// read with nothing waiting at once, and gives back what was written.
func TestDeviceTransport(t *testing.T) {
	path := filepath.Join(t.TempDir(), "device")
	if err := unix.Mkfifo(path, 0o600); err != nil {
		t.Skip("no named pipes here:", err)
	}
	d, err := openDevice(path)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = d.Close() }()
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Millisecond)
	defer cancel()
	if _, err = d.Receive(ctx); !errors.Is(err, context.DeadlineExceeded) {
		t.Fatalf("nothing waiting: %v", err)
	}
	if err = d.Send([]byte{4, 0x0e, 1, 9}); err != nil {
		t.Fatal(err)
	}
	got, err := d.Receive(context.Background())
	if err != nil || !bytes.Equal(got, []byte{4, 0x0e, 1, 9}) {
		t.Errorf("% x, %v", got, err)
	}
	ended, cancelNow := context.WithCancel(context.Background())
	cancelNow()
	_ = d.Send([]byte{1})
	if _, err = d.Receive(ended); !errors.Is(err, context.Canceled) {
		t.Errorf("a context already ended, with a packet waiting: %v", err)
	}
}
