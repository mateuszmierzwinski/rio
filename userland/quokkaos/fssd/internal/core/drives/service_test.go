package drives

import (
	"errors"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest"
)

// fakeVolumes is a volume table that mounts by setting MountPoint.
type fakeVolumes struct {
	vols    []Volume
	listErr error
	busy    bool
	mounts  int
}

func (f *fakeVolumes) List() ([]Volume, error) { return append([]Volume(nil), f.vols...), f.listErr }

func (f *fakeVolumes) Mount(v Volume, target string, ro bool) error {
	for i := range f.vols {
		if f.vols[i].Name == v.Name {
			f.vols[i].MountPoint, f.vols[i].ReadOnly = target, ro
		}
	}
	f.mounts++
	return nil
}

func (f *fakeVolumes) Unmount(target string) error {
	if f.busy {
		return ErrBusy
	}
	for i := range f.vols {
		if f.vols[i].MountPoint == target {
			f.vols[i].MountPoint = ""
		}
	}
	return nil
}

func newDrives() (Service, *fakeVolumes, *configtest.Memory) {
	v := &fakeVolumes{vols: []Volume{
		{Name: "mmcblk1p1", FSType: "vfat", Label: "BOOT", UUID: "1A2B", MountPoint: "/boot", Boot: true},
		{Name: "mmcblk1p2", FSType: "xfs", Label: "ROOT", UUID: "root-uuid", MountPoint: "/", Root: true},
		{Name: "nvme0n1p1", FSType: "xfs", Label: "DATA", UUID: "data-uuid"},
		{Name: "sda1", FSType: "vfat", Label: "DATA"},
		{Name: "sdb1", FSType: "unknown"},
	}}
	repo := configtest.New(config.Document{})
	return New(v, repo, "/volumes/"), v, repo
}

func TestListHidesBootAndSorts(t *testing.T) {
	s, _, _ := newDrives()
	l, err := s.List()
	if err != nil || len(l) != 4 || l[0].Name != "mmcblk1p2" || !l[0].Root || !l[0].Mounted {
		t.Fatalf("%+v %v", l, err)
	}
	if _, err := s.Get("1A2B"); !errors.Is(err, ErrNotFound) {
		t.Fatal("boot drive reachable")
	}
	if l[2].ID != "name:sda1" {
		t.Fatalf("id %q", l[2].ID)
	}
}

func TestMountNamesDirAfterLabelUniquely(t *testing.T) {
	s, v, _ := newDrives()
	if err := s.Mount("data-uuid", false); err != nil {
		t.Fatal(err)
	}
	if err := s.Mount("name:sda1", true); err != nil {
		t.Fatal(err)
	}
	if v.vols[2].MountPoint != "/volumes/DATA" || v.vols[3].MountPoint != "/volumes/DATA-2" || !v.vols[3].ReadOnly {
		t.Fatalf("%+v", v.vols)
	}
	dir, ro, ok := s.MountPoint("name:sda1")
	if !ok || !ro || dir != "/volumes/DATA-2" {
		t.Fatal("MountPoint")
	}
	if err := s.Mount("data-uuid", false); !errors.Is(err, ErrMounted) {
		t.Fatal("double mount")
	}
}

func TestMountRefusals(t *testing.T) {
	s, _, _ := newDrives()
	if err := s.Mount("name:sdb1", false); !errors.Is(err, ErrUnsupported) {
		t.Fatalf("err = %v", err)
	}
	if err := s.Mount("nope", false); !errors.Is(err, ErrNotFound) {
		t.Fatal("missing")
	}
	if _, _, ok := s.MountPoint("data-uuid"); ok {
		t.Fatal("unmounted drive has a mount point")
	}
}

func TestUnmountRules(t *testing.T) {
	s, v, _ := newDrives()
	if err := s.Unmount("root-uuid"); !errors.Is(err, ErrSystemDrive) {
		t.Fatal("root unmounted")
	}
	if err := s.Unmount("data-uuid"); !errors.Is(err, ErrNotMounted) {
		t.Fatal("not mounted")
	}
	_ = s.Mount("data-uuid", false)
	v.busy = true
	if err := s.Unmount("data-uuid"); !errors.Is(err, ErrBusy) {
		t.Fatal("busy")
	}
	v.busy = false
	if err := s.Unmount("data-uuid"); err != nil {
		t.Fatal(err)
	}
}

func TestAutomountRememberedAndApplied(t *testing.T) {
	s, v, repo := newDrives()
	if err := s.SetAutomount("data-uuid", true, true); err != nil {
		t.Fatal(err)
	}
	if err := s.SetAutomount("data-uuid", true, false); err != nil {
		t.Fatal(err)
	}
	if len(repo.Snapshot().Drives) != 1 {
		t.Fatal("preference duplicated")
	}
	if err := s.SetAutomount("ghost", true, false); !errors.Is(err, ErrNotFound) {
		t.Fatal("ghost")
	}
	if errs := s.MountAtStart(); len(errs) != 0 || v.vols[2].MountPoint == "" {
		t.Fatalf("errs %v", errs)
	}
	d, _ := s.Get("data-uuid")
	if !d.Automount || d.AutoReadOnly {
		t.Fatalf("%+v", d)
	}
	if errs := s.MountAtStart(); len(errs) != 0 || v.mounts != 1 {
		t.Fatal("mounted twice")
	}
}

func TestListError(t *testing.T) {
	s, v, _ := newDrives()
	v.listErr = errors.New("io")
	if _, err := s.List(); !errors.Is(err, ErrList) {
		t.Fatal("List")
	}
	if errs := s.MountAtStart(); len(errs) != 1 {
		t.Fatal("MountAtStart")
	}
	if _, err := s.Get("x"); !errors.Is(err, ErrList) {
		t.Fatal("Get")
	}
}
