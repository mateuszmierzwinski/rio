package main

import (
	"bytes"
	"context"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"golang.org/x/sys/unix"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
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

func TestFileStatus(t *testing.T) {
	path := filepath.Join(t.TempDir(), "status")
	out := fileStatus{path: path}
	if err := out.Write("present 1\n"); err != nil {
		t.Fatal(err)
	}
	if err := out.Write("present 0\n"); err != nil {
		t.Fatal(err)
	}
	if got, err := os.ReadFile(path); err != nil || string(got) != "present 0\n" {
		t.Errorf("%q, %v", got, err)
	}
	if _, err := os.Stat(path + ".part"); !errors.Is(err, fs.ErrNotExist) {
		t.Errorf("the part file was left: %v", err)
	}
	if err := (fileStatus{path: filepath.Join(t.TempDir(), "no", "such", "dir")}).Write("x"); err == nil {
		t.Error("writing where there is no directory did not fail")
	}
}

func TestSpoolCommands(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "cmd.d")
	if err := os.MkdirAll(dir, 0o700); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "stale"), []byte("disable\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	spool, err := newSpool(dir)
	if err != nil {
		t.Fatal(err)
	}
	if _, waiting := spool.Next(); waiting {
		t.Fatal("a command from before the service started was taken")
	}
	for name, text := range map[string]string{"2": "enable\n", "1": "connect a1:b2:c3:d4:e5:f6\n", ".3": "disable\n", "0": "nonsense\n",
		"00": strings.Repeat("x", 4000)} {
		if err := os.WriteFile(filepath.Join(dir, name), []byte(text), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Mkdir(filepath.Join(dir, "05"), 0o700); err != nil {
		t.Fatal(err)
	}
	first, ok1 := spool.Next()
	second, ok2 := spool.Next()
	_, ok3 := spool.Next()
	if !ok1 || !ok2 || ok3 || first.Verb != "connect" || second.Verb != "enable" {
		t.Errorf("%+v %v, %+v %v, a third: %v", first, ok1, second, ok2, ok3)
	}
	left, _ := os.ReadDir(dir)
	if len(left) != 2 { // the half-written one and the directory: neither is a command file
		t.Errorf("%d left in the directory", len(left))
	}
	if _, waiting := (spoolCommands{dir: filepath.Join(dir, "none")}).Next(); waiting {
		t.Error("a command from a directory that is not there")
	}
}

func TestDirBonds(t *testing.T) {
	bonds := dirBonds{dir: filepath.Join(t.TempDir(), "bluetooth")}
	mouse := hci.Address{6, 5, 4, 3, 2, 1}
	if bonds.Has(mouse) {
		t.Fatal("keys before any were kept")
	}
	bond := smp.Bond{EDIV: 7, KeySize: 16, HasLongTermKey: true}
	if err := bonds.Save(mouse, bond); err != nil {
		t.Fatal(err)
	}
	info, err := os.Stat(filepath.Join(bonds.dir, "01-02-03-04-05-06.bond"))
	if err != nil || info.Mode().Perm() != 0o600 {
		t.Fatalf("%v, %v", info, err)
	}
	if !bonds.Has(mouse) || bonds.Has(hci.Address{9}) {
		t.Error("which devices have keys")
	}
	if err = os.WriteFile(filepath.Join(bonds.dir, "01-02-03-04-05-06.bond"), []byte("nonsense"), 0o600); err != nil {
		t.Fatal(err)
	}
	if bonds.Has(mouse) {
		t.Error("a damaged file was taken for keys")
	}
}

func TestSystemRandom(t *testing.T) {
	a, err := systemRandom{}.Key()
	b, _ := systemRandom{}.Key()
	if err != nil || a == b || a == (smp.Key{}) {
		t.Errorf("% x, % x, %v", a, b, err)
	}
}
