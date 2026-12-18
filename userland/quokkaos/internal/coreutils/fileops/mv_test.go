package fileops

import (
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// exdevFS is a MemFS whose renames all cross file systems.
type exdevFS struct{ *coretest.MemFS }

// Rename always fails with EXDEV.
func (exdevFS) Rename(string, string) error { return syscall.EXDEV }

func TestMvRename(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	want(t, b.Run(mvTool{}, "", "-v", "/a", "/b"), 0, "renamed '/a' -> '/b'\n", "")
	if b.FS.Exists("/a") || b.FS.Content("/b") != "x" {
		t.Fatal("the rename")
	}
}

func TestMvIntoDirectory(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "A", 0o644)
	b.FS.WriteFile("/b", "B", 0o644)
	b.FS.MkdirAll("/d")
	wantStatus(t, b.Run(mvTool{}, "", "/a", "/b", "/d"), 0)
	if b.FS.Content("/d/a") != "A" || b.FS.Content("/d/b") != "B" {
		t.Fatal("into a directory")
	}
	b.FS.WriteFile("/c", "C", 0o644)
	wantStatus(t, b.Run(mvTool{}, "", "-t", "/d", "/c"), 0)
	if b.FS.Content("/d/c") != "C" {
		t.Fatal("-t")
	}
}

func TestMvRefusals(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "x", 0o644)
	b.FS.MkdirAll("/d/sub")
	want(t, b.Run(mvTool{}, "", "/nope", "/x"), 1, "", "mv: cannot stat '/nope': No such file or directory\n")
	want(t, b.Run(mvTool{}, "", "-T", "/f", "/d"), 1, "", "mv: cannot overwrite directory '/d' with non-directory\n")
	want(t, b.Run(mvTool{}, "", "-T", "/d", "/f"), 1, "", "mv: cannot overwrite non-directory '/f' with directory '/d'\n")
	want(t, b.Run(mvTool{}, "", "/f", "/f"), 1, "", "mv: '/f' and '/f' are the same file\n")
	want(t, b.Run(mvTool{}, ""), 1, "", "mv: missing file operand\nTry 'mv --help' for more information.\n")
	wantStatus(t, b.Run(mvTool{}, "", "--bogus", "/f", "/g"), 2)
}

func TestMvNoClobberAndUpdate(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "new", 0o644)
	b.FS.WriteFile("/b", "old", 0o644)
	wantStatus(t, b.Run(mvTool{}, "", "-n", "/a", "/b"), 0)
	if b.FS.Content("/b") != "old" || !b.FS.Exists("/a") {
		t.Fatal("-n")
	}
	later := b.FS.Now.Add(time.Hour)
	_ = b.FS.Chtimes("/b", later, later)
	wantStatus(t, b.Run(mvTool{}, "", "-u", "/a", "/b"), 0)
	if b.FS.Content("/b") != "old" {
		t.Fatal("-u replaced a newer file")
	}
	wantStatus(t, b.Run(mvTool{}, "", "-f", "/a", "/b"), 0)
	if b.FS.Content("/b") != "new" {
		t.Fatal("-f")
	}
}

func TestMvAcrossFileSystems(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/src/f", "data", 0o600)
	_ = b.FS.Symlink("f", "/src/l")
	_ = b.FS.Chown("/src/f", 1000, 100)
	env := envOf(b)
	env.FS = exdevFS{b.FS}
	if status := (mvTool{}).Run(t.Context(), env, []string{"/src", "/dst"}); status != 0 {
		t.Fatalf("status %d", status)
	}
	if b.FS.Exists("/src") || b.FS.Content("/dst/f") != "data" || modeOf(t, b, "/dst/f") != 0o600 {
		t.Fatal("the copy and removal")
	}
	if target, _ := b.FS.Readlink("/dst/l"); target != "f" || metaOf(t, b, "/dst/f").UID != 1000 {
		t.Fatal("the link and the owner")
	}
}
