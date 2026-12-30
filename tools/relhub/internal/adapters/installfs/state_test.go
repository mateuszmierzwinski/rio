// SPDX-License-Identifier: MIT

package installfs

import (
	"errors"
	"os"
	"path/filepath"
	"slices"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

func record(name, version string) client.Record {
	return client.Record{Manifest: manifest.Manifest{Name: name, Version: version}, Signature: "sig", KeyID: "key", Installed: 5}
}

func TestSaveLoadNames(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "state")
	state := State(dir)
	if names, err := state.Names(); err != nil || names != nil {
		t.Fatalf("before the first install: %v, %v", names, err)
	}
	for _, r := range []client.Record{record("editor", "1.1.5"), record("shell", "1.1.2"), record("editor", "1.1.6")} {
		if err := state.Save(r); err != nil {
			t.Fatal(err)
		}
	}
	got, found, err := state.Load("editor")
	if err != nil || !found || got.Version != "1.1.6" || got.Signature != "sig" {
		t.Fatalf("got %+v, %v, %v", got, found, err)
	}
	names, err := state.Names()
	if err != nil || !slices.Equal(names, []string{"editor", "shell"}) {
		t.Fatalf("names %v, %v", names, err)
	}
}

func TestLoadOfNothing(t *testing.T) {
	if _, found, err := State(t.TempDir()).Load("editor"); found || err != nil {
		t.Fatalf("got %v, %v", found, err)
	}
}

func TestADamagedRecordIsAnErrorNotAnAbsence(t *testing.T) {
	dir := t.TempDir()
	state := State(dir)
	for name, text := range map[string]string{"editor": "{half", "shell": `{"name":"editor","version":"9.9.9"}`} {
		if err := os.WriteFile(filepath.Join(dir, name+".json"), []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
		if _, found, err := state.Load(name); found || !errors.Is(err, ErrRecord) {
			t.Errorf("%s: got %v, %v", name, found, err)
		}
	}
}

func TestStateRefusesNamesThatArePaths(t *testing.T) {
	root := t.TempDir()
	state := State(filepath.Join(root, "state"))
	for _, name := range []string{"../escape", "/etc/cron.d/x", "a/b", ""} {
		if err := state.Save(record(name, "1.1.5")); !errors.Is(err, manifest.ErrName) {
			t.Errorf("Save(%q): got %v", name, err)
		}
		if _, _, err := state.Load(name); !errors.Is(err, manifest.ErrName) {
			t.Errorf("Load(%q): got %v", name, err)
		}
	}
	if entries, _ := os.ReadDir(root); len(entries) != 0 {
		t.Fatal("something was written for a refused name")
	}
}

func TestNamesIgnoresWhatIsNotARecord(t *testing.T) {
	dir := t.TempDir()
	for _, name := range []string{"README", "UPPER.json", ".record-123"} {
		if err := os.WriteFile(filepath.Join(dir, name), nil, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Mkdir(filepath.Join(dir, "dir.json"), 0o755); err != nil {
		t.Fatal(err)
	}
	if names, err := State(dir).Names(); err != nil || len(names) != 0 {
		t.Fatalf("names %v, %v", names, err)
	}
}

func TestAFailedWriteLeavesNoTemporaryFile(t *testing.T) {
	dir := t.TempDir()
	taken := filepath.Join(dir, "editor.json")
	if err := os.MkdirAll(filepath.Join(taken, "in-the-way"), 0o750); err != nil {
		t.Fatal(err)
	}
	if err := writeAtomically(taken, []byte("{}")); err == nil {
		t.Fatal("a record was written over a directory")
	}
	entries, err := os.ReadDir(dir)
	if err != nil || len(entries) != 1 {
		t.Fatalf("a temporary file was left behind: %v, %v", entries, err)
	}
}

func TestWriteSyncedReportsAFileItCannotWrite(t *testing.T) {
	file, err := os.CreateTemp(t.TempDir(), "record")
	if err != nil {
		t.Fatal(err)
	}
	if err := file.Close(); err != nil {
		t.Fatal(err)
	}
	if err := writeSynced(file, []byte("{}")); err == nil {
		t.Fatal("a write to a closed file was not reported")
	}
}
