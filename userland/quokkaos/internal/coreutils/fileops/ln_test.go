package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestLnHardAndSymbolic(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	want(t, b.Run(lnTool{}, "", "-v", "/a", "/h"), 0, "'/h' => '/a'\n", "")
	want(t, b.Run(lnTool{}, "", "-sv", "/a", "/s"), 0, "'/s' -> '/a'\n", "")
	if !sameFile(lstat(t, b, "/a"), lstat(t, b, "/h")) {
		t.Fatal("hard link")
	}
	if target, _ := b.FS.Readlink("/s"); target != "/a" {
		t.Fatal("symbolic link")
	}
	want(t, b.Run(lnTool{}, "", "-s", "/a", "/s"), 1, "", "ln: failed to create symbolic link '/s': File exists\n")
	want(t, b.Run(lnTool{}, "", "/a", "/h"), 1, "", "ln: failed to create hard link '/h': File exists\n")
	b.FS.MkdirAll("/d")
	want(t, b.Run(lnTool{}, "", "/d", "/dh"), 1, "", "ln: '/d': hard link not allowed for directory\n")
}

func TestLnForceAndDirectories(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	b.FS.WriteFile("/b", "y", 0o644)
	b.FS.MkdirAll("/d")
	wantStatus(t, b.Run(lnTool{}, "", "-sf", "/a", "/b"), 0)
	if target, _ := b.FS.Readlink("/b"); target != "/a" {
		t.Fatal("-f did not replace")
	}
	wantStatus(t, b.Run(lnTool{}, "", "-s", "/a", "/d"), 0)
	if target, _ := b.FS.Readlink("/d/a"); target != "/a" {
		t.Fatal("into a directory")
	}
	wantStatus(t, b.Run(lnTool{}, "", "-s", "-t", "/d", "/b"), 0)
	if !b.FS.Exists("/d/b") {
		t.Fatal("-t")
	}
	want(t, b.Run(lnTool{}, "", "-sfT", "/a", "/d"), 1, "", "ln: '/d': cannot overwrite directory\n")
	want(t, b.Run(lnTool{}, "", "-sf", "/a", "/a"), 1, "", "ln: '/a' and '/a' are the same file\n")
}

func TestLnOneOperandAndRelative(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/usr/lib/libx.so", "", 0o644)
	b.FS.MkdirAll("/usr/bin")
	b.FS.Cwd = "/usr/bin"
	wantStatus(t, b.Run(lnTool{}, "", "-s", "/usr/lib/libx.so"), 0)
	if target, _ := b.FS.Readlink("/usr/bin/libx.so"); target != "/usr/lib/libx.so" {
		t.Fatal("one operand makes the link here")
	}
	want(t, b.Run(lnTool{}, "", "-srv", "/usr/lib/libx.so", "/usr/bin/rel"), 0, "'/usr/bin/rel' -> '../lib/libx.so'\n", "")
	want(t, b.Run(lnTool{}, "", "-r", "/a", "/b"), 1, "",
		"ln: cannot do --relative without --symbolic\nTry 'ln --help' for more information.\n")
	want(t, b.Run(lnTool{}, ""), 1, "", "ln: missing file operand\nTry 'ln --help' for more information.\n")
	wantStatus(t, b.Run(lnTool{}, "", "-k", "/a"), 2)
}

func TestLinkAndUnlink(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	want(t, b.Run(linkTool{}, "", "/a", "/b"), 0, "", "")
	want(t, b.Run(linkTool{}, "", "/a", "/b"), 1, "", "link: cannot create link '/b' to '/a': File exists\n")
	want(t, b.Run(linkTool{}, "", "/a"), 1, "", "link: missing operand after '/a'\nTry 'link --help' for more information.\n")
	want(t, b.Run(linkTool{}, "", "/a", "/b", "/c"), 1, "", "link: extra operand '/c'\nTry 'link --help' for more information.\n")
	want(t, b.Run(unlinkTool{}, "", "/b"), 0, "", "")
	if b.FS.Exists("/b") || !b.FS.Exists("/a") {
		t.Fatal("unlink")
	}
	b.FS.MkdirAll("/d")
	want(t, b.Run(unlinkTool{}, "", "/d"), 1, "", "unlink: cannot unlink '/d': Is a directory\n")
	want(t, b.Run(unlinkTool{}, "", "/none"), 1, "", "unlink: cannot unlink '/none': No such file or directory\n")
	want(t, b.Run(unlinkTool{}, ""), 1, "", "unlink: missing operand\nTry 'unlink --help' for more information.\n")
	wantStatus(t, b.Run(unlinkTool{}, "", "-x", "/a"), 2)
}
