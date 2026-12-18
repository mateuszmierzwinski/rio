package rcstate

import (
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
)

func TestMarkMovesBetweenStates(t *testing.T) {
	d := Dir{Path: t.TempDir()}
	if d.StateOf("sshd") != openrc.Stopped {
		t.Fatal("a new service is not stopped")
	}
	for _, st := range []openrc.State{openrc.Starting, openrc.Started, openrc.Stopping, openrc.Stopped, openrc.FailedSt} {
		if err := d.Mark("sshd", st); err != nil || d.StateOf("sshd") != st {
			t.Fatalf("mark %s: %v, now %s", st, err, d.StateOf("sshd"))
		}
	}
	if l := d.List(openrc.FailedSt); len(l) != 1 || l[0] != "sshd" {
		t.Fatalf("list %v", l)
	}
}

func TestValuesRoundTripAndNamesAreChecked(t *testing.T) {
	d := Dir{Path: t.TempDir()}
	if err := d.SetValue("sshd", "port", "22"); err != nil {
		t.Fatal(err)
	}
	if v, ok := d.Value("sshd", "port"); !ok || v != "22" {
		t.Fatalf("%q %v", v, ok)
	}
	for _, bad := range [][2]string{{"../x", "k"}, {"sshd", "../../etc"}, {"a/b", "k"}} {
		if d.SetValue(bad[0], bad[1], "v") == nil || d.Mark(bad[0], openrc.Started) == nil && bad[0] != "sshd" {
			t.Errorf("%v accepted", bad)
		}
	}
}

func TestAPlantedSymlinkIsNotFollowed(t *testing.T) {
	dir := t.TempDir()
	d := Dir{Path: filepath.Join(dir, "state")}
	victim := filepath.Join(dir, "victim")
	if err := os.WriteFile(victim, []byte("keep"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(d.Path, "options", "sshd"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(victim, filepath.Join(d.Path, "options", "sshd", "port")); err != nil {
		t.Fatal(err)
	}
	_ = d.SetValue("sshd", "port", "evil")
	if b, _ := os.ReadFile(victim); string(b) != "keep" {
		t.Fatalf("followed a symlink: victim now %q", b)
	}
}

func TestPathsNeverFollowLinks(t *testing.T) {
	dir := t.TempDir()
	victim := filepath.Join(dir, "victim")
	if err := os.WriteFile(victim, []byte("keep"), 0o600); err != nil {
		t.Fatal(err)
	}
	link := filepath.Join(dir, "link")
	if err := os.Symlink(victim, link); err != nil {
		t.Fatal(err)
	}
	if err := (Paths{}).CreateFile(link, 0o644, true); err == nil {
		t.Fatal("truncated through a link")
	}
	sub := filepath.Join(dir, "sub")
	if err := (Paths{}).Mkdir(sub, 0o750); err != nil {
		t.Fatal(err)
	}
	if fi, _ := os.Stat(sub); fi.Mode().Perm() != 0o750 {
		t.Fatalf("mode %v", fi.Mode())
	}
	if err := os.Symlink(victim, filepath.Join(sub, "inner")); err != nil {
		t.Fatal(err)
	}
	if err := (Paths{}).EmptyDir(sub); err != nil {
		t.Fatal(err)
	}
	if b, _ := os.ReadFile(victim); string(b) != "keep" {
		t.Fatal("emptying followed a link")
	}
	if uid, err := (Paths{}).ParentOwner(sub); err != nil || uid != os.Getuid() {
		t.Fatalf("parent owner %d %v", uid, err)
	}
}
