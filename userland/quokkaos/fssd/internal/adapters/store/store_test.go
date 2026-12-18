package store

import (
	"errors"
	"os"
	"path/filepath"
	"sync"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

var errNo = errors.New("no")

func TestOpenCreatesPrivateDirAndDefaults(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "state")
	r, err := Open(dir)
	if err != nil {
		t.Fatal(err)
	}
	st, _ := os.Stat(dir)
	if st.Mode().Perm() != dirMode {
		t.Fatalf("dir mode %v", st.Mode().Perm())
	}
	if len(r.Snapshot().Protocols) != 4 {
		t.Fatal("defaults not filled")
	}
}

func TestUpdatePersistsAtomicallyWithMode(t *testing.T) {
	dir := t.TempDir()
	r, _ := Open(dir)
	err := r.Update(func(d *config.Document) error {
		d.Users = append(d.Users, config.User{Name: "admin", Admin: true})
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
	st, err := os.Stat(filepath.Join(dir, configFile))
	if err != nil || st.Mode().Perm() != fileMode {
		t.Fatalf("file mode %v %v", st, err)
	}
	again, err := Open(dir)
	if err != nil || len(again.Snapshot().Users) != 1 {
		t.Fatalf("reload: %v", err)
	}
	entries, _ := os.ReadDir(dir)
	if len(entries) != 1 {
		t.Fatalf("temporary file left behind: %v", entries)
	}
}

func TestFailedUpdateChangesNothing(t *testing.T) {
	r, _ := Open(t.TempDir())
	err := r.Update(func(d *config.Document) error {
		d.Users = append(d.Users, config.User{Name: "x"})
		return errNo
	})
	if !errors.Is(err, errNo) || len(r.Snapshot().Users) != 0 {
		t.Fatal("failed update leaked")
	}
}

func TestSnapshotIsACopy(t *testing.T) {
	r, _ := Open(t.TempDir())
	s := r.Snapshot()
	s.Users = append(s.Users, config.User{Name: "x"})
	if len(r.Snapshot().Users) != 0 {
		t.Fatal("snapshot aliased")
	}
}

func TestCorruptFileRefused(t *testing.T) {
	dir := t.TempDir()
	_ = os.WriteFile(filepath.Join(dir, configFile), []byte("{nope"), 0o600)
	if _, err := Open(dir); !errors.Is(err, ErrCorrupt) {
		t.Fatalf("err = %v", err)
	}
}

func TestUnreadableStateDir(t *testing.T) {
	file := filepath.Join(t.TempDir(), "f")
	_ = os.WriteFile(file, nil, 0o600)
	if _, err := Open(filepath.Join(file, "sub")); !errors.Is(err, ErrStateDir) {
		t.Fatalf("err = %v", err)
	}
}

func TestWriteAtomicFailsInMissingDir(t *testing.T) {
	if err := writeAtomic(filepath.Join(t.TempDir(), "no", "x.json"), []byte("{}")); !errors.Is(err, ErrWrite) {
		t.Fatalf("err = %v", err)
	}
}

func TestConcurrentUpdatesAllLand(t *testing.T) {
	r, _ := Open(t.TempDir())
	var wg sync.WaitGroup
	for i := range 20 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			_ = r.Update(func(d *config.Document) error {
				d.Drives = append(d.Drives, config.DrivePref{ID: string(rune('a' + i))})
				return nil
			})
			_ = r.Snapshot()
		}()
	}
	wg.Wait()
	if len(r.Snapshot().Drives) != 20 {
		t.Fatalf("lost updates: %d", len(r.Snapshot().Drives))
	}
}
