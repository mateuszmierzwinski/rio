package lines

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestTeeWritesEveryOutput(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/old", "previous\n", 0o644)
	want(t, b.Run(teeTool{}, "data\n", "/old", "/new"), "data\n", 0)
	if b.FS.Content("/old") != "data\n" || b.FS.Content("/new") != "data\n" {
		t.Errorf("files %q %q", b.FS.Content("/old"), b.FS.Content("/new"))
	}
}

func TestTeeAppends(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/log", "one\n", 0o644)
	want(t, b.Run(teeTool{}, "two\n", "-a", "/log"), "two\n", 0)
	want(t, b.Run(teeTool{}, "three\n", "--append", "-i", "-p", "/log"), "three\n", 0)
	if got := b.FS.Content("/log"); got != "one\ntwo\nthree\n" {
		t.Errorf("log %q", got)
	}
}

func TestTeeKeepsGoingPastAFailedFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/dir")
	r := b.Run(teeTool{}, "x\n", "/dir", "/no/such/dir/f", "/ok")
	want(t, r, "x\n", 1)
	if b.FS.Content("/ok") != "x\n" {
		t.Errorf("ok %q", b.FS.Content("/ok"))
	}
	if r.Err != "tee: /dir: Is a directory\ntee: /no/such/dir/f: No such file or directory\n" {
		t.Errorf("stderr %q", r.Err)
	}
}
