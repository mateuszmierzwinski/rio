package fileops

// Hostile input for the commands that change files: the classes GNU
// coreutils, busybox and toybox have had advisories for — recursive
// removal of "/", symlink races and redirection during recursion
// (CVE-2017-18018 chown/chmod -R following links, CVE-2011-4089-style link
// tricks), copying or moving a tree into itself, ln writing through a
// link, dd reading past the end, and control characters in names reaching
// the terminal (CVE-2021-28831-class escape injection).

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestCVERmRecursiveRootIsRefused(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/passwd", "root", 0o644)
	msg := "rm: it is dangerous to operate recursively on '/'\nrm: use --no-preserve-root to override this failsafe\n"
	for _, p := range []string{"/", "//", "/.//", "/tmp/..", "/../.."} {
		r := b.Run(rmTool{}, "", "-rf", p)
		if r.Status != 1 || (r.Err != msg && !strings.Contains(r.Err, "refusing to remove")) {
			t.Fatalf("%s: %+v", p, r)
		}
	}
	b.FS.Cwd = "/tmp"
	want(t, b.Run(rmTool{}, "", "-rf", "--preserve-root", "../"), 1, "",
		"rm: refusing to remove '.' or '..' directory: skipping '../'\n")
	if b.FS.Content("/etc/passwd") != "root" {
		t.Fatal("something under / was removed")
	}
}

func TestCVERmDoesNotFollowLinksOutOfTheTree(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/outside/precious", "keep", 0o644)
	b.FS.WriteFile("/tree/f", "", 0o644)
	_ = b.FS.Symlink("/outside", "/tree/dirlink")
	_ = b.FS.Symlink("../outside/precious", "/tree/filelink")
	wantStatus(t, b.Run(rmTool{}, "", "-rf", "/tree"), 0)
	if b.FS.Exists("/tree") || b.FS.Content("/outside/precious") != "keep" {
		t.Fatal("rm -r followed a link out of the tree")
	}
}

func TestCVECpIntoItselfIsRefused(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a/f", "x", 0o644)
	want(t, b.Run(cpTool{}, "", "-r", "/a", "/a/b"), 1, "", "cp: cannot copy a directory, '/a', into itself, '/a/b'\n")
	b.FS.Cwd = "/"
	want(t, b.Run(cpTool{}, "", "-r", "a", "a"), 1, "", "cp: cannot copy a directory, 'a', into itself, 'a/a'\n")
	_ = b.FS.Symlink("/a", "/alias")
	want(t, b.Run(cpTool{}, "", "-r", "/a", "/alias/sub"), 1, "",
		"cp: cannot copy a directory, '/a', into itself, '/alias/sub'\n")
	if b.FS.Exists("/a/b") || b.FS.Exists("/a/sub") {
		t.Fatal("a copy was started")
	}
}

func TestCVEMvIntoItselfIsRefused(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/dir/sub")
	want(t, b.Run(mvTool{}, "", "/dir", "/dir/sub"), 1, "",
		"mv: cannot move '/dir' to a subdirectory of itself, '/dir/sub/dir'\n")
	want(t, b.Run(mvTool{}, "", "-T", "/dir", "/dir/new"), 1, "",
		"mv: cannot move '/dir' to a subdirectory of itself, '/dir/new'\n")
	if !b.FS.Exists("/dir/sub") {
		t.Fatal("the tree moved")
	}
}

func TestCVEChmodRecursiveDoesNotFollowLinks(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/shadow", "", 0o600)
	b.FS.WriteFile("/home/u/f", "", 0o600)
	_ = b.FS.Symlink("/etc/shadow", "/home/u/evil")
	_ = b.FS.Symlink("/etc", "/home/u/etcdir")
	wantStatus(t, b.Run(chmodTool{}, "", "-R", "777", "/home/u"), 0)
	if modeOf(t, b, "/etc/shadow") != 0o600 || modeOf(t, b, "/etc") != 0o755 {
		t.Fatal("chmod -R followed a link")
	}
	if modeOf(t, b, "/home/u/f") != 0o777 {
		t.Fatal("the tree was not changed")
	}
}

func TestCVEChownRecursiveDoesNotFollowLinks(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/etc/shadow", "", 0o600)
	b.FS.WriteFile("/home/u/f", "", 0o600)
	_ = b.FS.Symlink("/etc/shadow", "/home/u/evil")
	wantStatus(t, b.Run(chownTool{}, "", "-R", "bob", "/home/u"), 0)
	if metaOf(t, b, "/etc/shadow").UID != 0 || metaOf(t, b, "/home/u/evil").UID != 1000 {
		t.Fatal("chown -R followed a link")
	}
}

func TestCVELnForceDoesNotWriteThroughALinkToADirectory(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/real")
	b.FS.WriteFile("/x", "", 0o644)
	_ = b.FS.Symlink("/real", "/current")
	wantStatus(t, b.Run(lnTool{}, "", "-sfn", "/x", "/current"), 0)
	if target, _ := b.FS.Readlink("/current"); target != "/x" {
		t.Fatal("-n did not replace the link")
	}
	if entries, _ := b.FS.ReadDir("/real"); len(entries) != 0 {
		t.Fatal("-n wrote into the directory")
	}
	_ = b.FS.Remove("/current")
	_ = b.FS.Symlink("/real", "/current")
	wantStatus(t, b.Run(lnTool{}, "", "-sf", "/x", "/current"), 0)
	if target, _ := b.FS.Readlink("/current"); target != "/real" {
		t.Fatal("without -n the link to the directory was replaced")
	}
	if !b.FS.Exists("/real/x") {
		t.Fatal("without -n the link goes inside the directory, as GNU")
	}
}

func TestCVEDDHugeCountStopsAtEndOfInput(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(ddTool{}, "small", "bs=1M", "count=9000000000000", "status=noxfer")
	want(t, r, 0, "small", "0+1 records in\n0+1 records out\n")
	r = b.Run(ddTool{}, "small", "bs=1", "count=99999999999")
	if r.Status != 0 || r.Out != "small" {
		t.Fatalf("%+v", r)
	}
	want(t, b.Run(ddTool{}, "", "bs=99999999999999999999G"), 1, "",
		"dd: invalid number: '99999999999999999999G'\nTry 'dd --help' for more information.\n")
}

func TestCVEControlCharactersInNamesAreEscaped(t *testing.T) {
	b := coretest.NewBench()
	name := "/evil\x1b]0;pwned\x07\nrm: fake"
	b.FS.WriteFile(name, "", 0o644)
	r := b.Run(rmTool{}, "", "-v", name)
	if r.Status != 0 || strings.ContainsAny(r.Out, "\x1b\x07") || strings.Count(r.Out, "\n") != 1 {
		t.Fatalf("%q", r.Out)
	}
	r = b.Run(rmTool{}, "", name)
	if strings.ContainsAny(r.Err, "\x1b\x07") || strings.Count(r.Err, "\n") != 1 {
		t.Fatalf("%q", r.Err)
	}
}

func TestCVEMalformedModesAreRefusedCleanly(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o644)
	modes := []string{",", "u+,", "ugoa", "7777777777", "u+\n", "a+r\x00", strings.Repeat("u+r", 10000) + "!"}
	for _, m := range modes {
		want(t, b.Run(chmodTool{}, "", m, "/f"), 1, "", "chmod: invalid mode: "+coreutils.QuoteAlways(m)+"\n")
	}
	if modeOf(t, b, "/f") != 0o644 {
		t.Fatal("a refused mode changed the file")
	}
}

func TestCVEInstallAndCpDoNotWriteThroughDanglingLinks(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/src", "payload", 0o644)
	_ = b.FS.Symlink("/etc/cron.d/evil", "/tmp/out")
	wantStatus(t, b.Run(cpTool{}, "", "/src", "/tmp/out"), 1)
	if b.FS.Exists("/etc/cron.d/evil") {
		t.Fatal("cp created the link's target")
	}
}
