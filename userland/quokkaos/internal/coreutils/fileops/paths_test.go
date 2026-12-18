package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestCanonical(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/real/sub")
	_ = b.FS.Symlink("/real", "/abs")
	_ = b.FS.Symlink("../real/sub", "/real/rel")
	_ = b.FS.Symlink("loop", "/loop")
	b.FS.Cwd = "/real"
	cases := map[string]string{
		"/abs/sub/x":  "/real/sub/x",
		"rel/new":     "/real/sub/new",
		"/abs/../etc": "/etc",
		"/loop/x":     "/loop/x",
		"sub/./y":     "/real/sub/y",
	}
	for in, want := range cases {
		if got := canonical(b.FS, in); got != want {
			t.Errorf("%s: %s, want %s", in, got, want)
		}
	}
}

func TestIsDirAtAndExists(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/d")
	_ = b.FS.Symlink("/d", "/l")
	_ = b.FS.Symlink("/none", "/dangling")
	if !isDirAt(b.FS, "/l", false) || isDirAt(b.FS, "/l", true) {
		t.Fatal("isDirAt")
	}
	if !exists(b.FS, "/dangling") || exists(b.FS, "/none") {
		t.Fatal("exists")
	}
}
