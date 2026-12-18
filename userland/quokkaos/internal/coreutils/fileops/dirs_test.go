package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestMkdir(t *testing.T) {
	b := coretest.NewBench()
	want(t, b.Run(mkdirTool{}, "", "-v", "/a"), 0, "mkdir: created directory '/a'\n", "")
	want(t, b.Run(mkdirTool{}, "", "/a"), 1, "", "mkdir: cannot create directory '/a': File exists\n")
	want(t, b.Run(mkdirTool{}, "", "/x/y"), 1, "", "mkdir: cannot create directory '/x/y': No such file or directory\n")
	want(t, b.Run(mkdirTool{}, ""), 1, "", "mkdir: missing operand\nTry 'mkdir --help' for more information.\n")
	wantStatus(t, b.Run(mkdirTool{}, "", "-z", "/q"), 2)
}

func TestMkdirParents(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/a")
	want(t, b.Run(mkdirTool{}, "", "-pv", "/a/b/c"), 0,
		"mkdir: created directory '/a/b'\nmkdir: created directory '/a/b/c'\n", "")
	want(t, b.Run(mkdirTool{}, "", "-p", "/a/b/c"), 0, "", "")
	b.FS.WriteFile("/f", "", 0o644)
	want(t, b.Run(mkdirTool{}, "", "-p", "/f/g"), 1, "", "mkdir: cannot create directory '/f': File exists\n")
}

func TestMkdirMode(t *testing.T) {
	b := coretest.NewBench()
	wantStatus(t, b.Run(mkdirTool{}, "", "-m", "700", "/o"), 0)
	wantStatus(t, b.Run(mkdirTool{}, "", "-m", "u=rwx,g=rx,o=", "/s"), 0)
	wantStatus(t, b.Run(mkdirTool{}, "", "-p", "-m", "1777", "/p/q"), 0)
	if modeOf(t, b, "/o") != 0o700 || modeOf(t, b, "/s") != 0o750 || modeOf(t, b, "/p/q") != 0o1777 {
		t.Fatalf("%o %o %o", modeOf(t, b, "/o"), modeOf(t, b, "/s"), modeOf(t, b, "/p/q"))
	}
	if modeOf(t, b, "/p") != 0o777 {
		t.Fatal("-m changed a parent")
	}
	want(t, b.Run(mkdirTool{}, "", "-m", "abc", "/z"), 1, "", "mkdir: invalid mode 'abc'\n")
}

func TestRmdir(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/a/b/c")
	b.FS.WriteFile("/full/f", "", 0o644)
	want(t, b.Run(rmdirTool{}, "", "/full"), 1, "", "rmdir: failed to remove '/full': Directory not empty\n")
	want(t, b.Run(rmdirTool{}, "", "--ignore-fail-on-non-empty", "/full"), 0, "", "")
	want(t, b.Run(rmdirTool{}, "", "/full/f"), 1, "", "rmdir: failed to remove '/full/f': Not a directory\n")
	want(t, b.Run(rmdirTool{}, "", "-pv", "/a/b/c"), 0,
		"rmdir: removing directory, '/a/b/c'\nrmdir: removing directory, '/a/b'\nrmdir: removing directory, '/a'\n", "")
	if b.FS.Exists("/a") {
		t.Fatal("-p left a parent")
	}
	want(t, b.Run(rmdirTool{}, ""), 1, "", "rmdir: missing operand\nTry 'rmdir --help' for more information.\n")
	wantStatus(t, b.Run(rmdirTool{}, "", "-x", "/q"), 2)
}

func TestRmdirParentsStopsAtAFullParent(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/a/b")
	b.FS.WriteFile("/a/keep", "", 0o644)
	want(t, b.Run(rmdirTool{}, "", "-p", "--ignore-fail-on-non-empty", "/a/b"), 0, "", "")
	if b.FS.Exists("/a/b") || !b.FS.Exists("/a") {
		t.Fatal("rmdir -p")
	}
}
