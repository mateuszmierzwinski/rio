package rclinks

import (
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

func setup(t *testing.T) (Links, string) {
	dir := t.TempDir()
	root := runlevel.Root{InitD: filepath.Join(dir, "init.d"), ConfD: filepath.Join(dir, "conf.d"),
		Runlevels: filepath.Join(dir, "runlevels")}
	if err := os.MkdirAll(root.InitD, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(root.InitD, "sshd"), []byte("#!/sbin/openrc-run\n"), 0o755); err != nil { // #nosec G306 -- a script fixture
		t.Fatal(err)
	}
	return Links{Root: root}, dir
}

func TestAddDelShowMask(t *testing.T) {
	l, _ := setup(t)
	if err := l.Add("sshd", "default"); err != nil {
		t.Fatal(err)
	}
	if err := l.Add("sshd", "boot"); err != nil {
		t.Fatal(err)
	}
	shown := l.Show(osfs.Files{})
	if len(shown["sshd"]) != 2 || shown["sshd"][0] != "boot" {
		t.Fatalf("show %v", shown)
	}
	if err := l.Del("sshd", "boot"); err != nil {
		t.Fatal(err)
	}
	if err := l.Del("sshd", "boot"); !errors.Is(err, ErrNotEnabled) {
		t.Fatalf("second del: %v", err)
	}
	if err := l.Add("nope", "default"); !errors.Is(err, ErrNoService) {
		t.Fatalf("missing service: %v", err)
	}
	if err := l.Mask("sshd"); err != nil || !runlevel.Masked(osfs.Files{}, l.Root)["sshd"] {
		t.Fatalf("mask: %v", err)
	}
	if err := l.Unmask("sshd"); err != nil || runlevel.Masked(osfs.Files{}, l.Root)["sshd"] {
		t.Fatalf("unmask: %v", err)
	}
}

func TestTraversalIsRefused(t *testing.T) {
	l, dir := setup(t)
	victim := filepath.Join(dir, "victim")
	if err := os.WriteFile(victim, []byte("x"), 0o600); err != nil {
		t.Fatal(err)
	}
	for _, c := range [][2]string{{"../victim", "default"}, {"sshd", "../.."}, {"../../victim", "x"}, {"", "default"}} {
		if err := l.Del(c[0], c[1]); !errors.Is(err, ErrBadName) {
			t.Errorf("del %v: %v", c, err)
		}
		if err := l.Add(c[0], c[1]); !errors.Is(err, ErrBadName) {
			t.Errorf("add %v: %v", c, err)
		}
	}
	if err := l.Mask("../victim"); !errors.Is(err, ErrBadName) {
		t.Errorf("mask: %v", err)
	}
	if _, err := os.Stat(victim); err != nil {
		t.Fatal("the victim was removed")
	}
}
