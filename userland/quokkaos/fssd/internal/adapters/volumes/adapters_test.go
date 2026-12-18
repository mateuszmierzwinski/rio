package volumes

import (
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
)

func TestMinikernList(t *testing.T) {
	p := filepath.Join(t.TempDir(), "volumes")
	_ = os.WriteFile(p, []byte(sampleVolumes), 0o600)
	v, err := NewMinikern(p).List()
	if err != nil || len(v) != 4 {
		t.Fatalf("%v %v", v, err)
	}
	if _, err := NewMinikern(p + ".missing").List(); !errors.Is(err, drives.ErrList) {
		t.Fatal("missing file")
	}
}

// TestMinikernMountRefusesBadNameWithoutSyscall: a name that is not a bare
// device name never reaches mount(2). (A real mount needs root and a
// device, which tests never have.)
func TestMinikernMountRefusesBadNameWithoutSyscall(t *testing.T) {
	m := NewMinikern("/nonexistent")
	if err := m.Mount(drives.Volume{Name: "../sda"}, t.TempDir(), false); !errors.Is(err, drives.ErrNotFound) {
		t.Fatalf("err = %v", err)
	}
}

func TestMinikernUnmountOfNonMountIsMapped(t *testing.T) {
	err := NewMinikern("/nonexistent").Unmount(t.TempDir())
	if !errors.Is(err, drives.ErrPermission) && !errors.Is(err, drives.ErrNotMounted) {
		t.Fatalf("err = %v", err)
	}
}

func TestHostListsAndRefusesMounts(t *testing.T) {
	p := filepath.Join(t.TempDir(), "mountinfo")
	_ = os.WriteFile(p, []byte(sampleMountinfo), 0o600)
	h := NewHost(p)
	v, err := h.List()
	if err != nil || len(v) != 3 || v[0].Bytes <= 0 {
		t.Fatalf("%+v %v", v, err)
	}
	if !errors.Is(h.Mount(v[0], "/x", false), drives.ErrHostMode) || !errors.Is(h.Unmount("/x"), drives.ErrHostMode) {
		t.Fatal("host mode must refuse")
	}
	if _, err := NewHost(p + ".no").List(); !errors.Is(err, drives.ErrList) {
		t.Fatal("missing")
	}
	if totalBytes("/nonexistent/dir") != 0 {
		t.Fatal("totalBytes")
	}
}
