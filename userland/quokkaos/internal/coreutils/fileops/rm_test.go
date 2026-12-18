package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestRmFiles(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "", 0o644)
	want(t, b.Run(rmTool{}, "", "-v", "/a"), 0, "removed '/a'\n", "")
	want(t, b.Run(rmTool{}, "", "/a"), 1, "", "rm: cannot remove '/a': No such file or directory\n")
	want(t, b.Run(rmTool{}, "", "-f", "/a"), 0, "", "")
	want(t, b.Run(rmTool{}, "", "-f"), 0, "", "")
	want(t, b.Run(rmTool{}, ""), 1, "", "rm: missing operand\nTry 'rm --help' for more information.\n")
	wantStatus(t, b.Run(rmTool{}, "", "-q", "/a"), 2)
}

func TestRmDirectories(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/d/sub/f", "", 0o644)
	b.FS.MkdirAll("/e")
	want(t, b.Run(rmTool{}, "", "/d"), 1, "", "rm: cannot remove '/d': Is a directory\n")
	want(t, b.Run(rmTool{}, "", "-d", "/e"), 0, "", "")
	want(t, b.Run(rmTool{}, "", "-d", "/d"), 1, "", "rm: cannot remove '/d': Directory not empty\n")
	want(t, b.Run(rmTool{}, "", "-rv", "/d"), 0,
		"removed '/d/sub/f'\nremoved directory '/d/sub'\nremoved directory '/d'\n", "")
	if b.FS.Exists("/d") {
		t.Fatal("the tree is still there")
	}
}

func TestRmRefusesDotAndDotDot(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/d")
	for _, p := range []string{".", "..", "/d/..", "./"} {
		want(t, b.Run(rmTool{}, "", "-rf", p), 1, "", "rm: refusing to remove '.' or '..' directory: skipping "+coreutils.QuoteAlways(p)+"\n")
	}
	if !b.FS.Exists("/d") {
		t.Fatal("something was removed")
	}
}

func TestRmInteractiveIsRefused(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "", 0o644)
	for _, opt := range []string{"-i", "-I"} {
		want(t, b.Run(rmTool{}, "", opt, "/a"), 1, "", "rm: interactive prompts are not supported here; remove -i/-I\n")
	}
	if !b.FS.Exists("/a") {
		t.Fatal("removed without the prompt")
	}
}

func TestRmRemovesLinksNotTargets(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/keep/f", "x", 0o644)
	_ = b.FS.Symlink("/keep", "/l")
	wantStatus(t, b.Run(rmTool{}, "", "-r", "/l"), 0)
	if b.FS.Exists("/l") || b.FS.Content("/keep/f") != "x" {
		t.Fatal("rm -r on a link to a directory")
	}
}
