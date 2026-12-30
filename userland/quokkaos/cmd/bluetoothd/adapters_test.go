package main

import (
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"testing"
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
