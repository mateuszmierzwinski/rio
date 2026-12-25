package sysarea

import (
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// areaFile is a file of the area's size whose change counter is changes
// and whose last byte is 0x5a: a stand-in for the device.
func areaFile(t *testing.T, changes byte) string {
	t.Helper()
	b := make([]byte, stats.SystemInfoBytes)
	b[changesAt] = changes
	b[len(b)-1] = 0x5a
	path := filepath.Join(t.TempDir(), "system_info")
	if err := os.WriteFile(path, b, 0o600); err != nil {
		t.Fatal(err)
	}
	return path
}

func TestPictureIsTheWholeAreaWhenNobodyWrites(t *testing.T) {
	a, err := Open(areaFile(t, 4))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = a.Close() })
	b, err := a.Picture()
	if err != nil || len(b) != stats.SystemInfoBytes || b[len(b)-1] != 0x5a || b[changesAt] != 4 {
		t.Fatalf("picture: %d bytes, err %v", len(b), err)
	}
}

func TestPictureGivesUpOnAnAreaThatStaysOdd(t *testing.T) {
	a, err := Open(areaFile(t, 5))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = a.Close() })
	if _, err := a.Picture(); !errors.Is(err, ErrBusy) {
		t.Fatalf("err = %v, want ErrBusy", err)
	}
}

func TestOpenOfNothingFails(t *testing.T) {
	if _, err := Open(filepath.Join(t.TempDir(), "absent")); err == nil {
		t.Fatal("opened a file that is not there")
	}
}
