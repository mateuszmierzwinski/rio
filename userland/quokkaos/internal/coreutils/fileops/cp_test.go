package fileops

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestCpFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "data", 0o640)
	want(t, b.Run(cpTool{}, "", "-v", "/a", "/b"), 0, "'/a' -> '/b'\n", "")
	if b.FS.Content("/b") != "data" || modeOf(t, b, "/b") != 0o640 {
		t.Fatal("the copy")
	}
}

func TestCpIntoDirectoryAndTargetDir(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "A", 0o644)
	b.FS.WriteFile("/b", "B", 0o644)
	b.FS.MkdirAll("/d")
	wantStatus(t, b.Run(cpTool{}, "", "/a", "/b", "/d"), 0)
	wantStatus(t, b.Run(cpTool{}, "", "-t", "/d", "/a"), 0)
	if b.FS.Content("/d/a") != "A" || b.FS.Content("/d/b") != "B" {
		t.Fatal("into a directory")
	}
	want(t, b.Run(cpTool{}, "", "/a", "/b", "/a"), 1, "", "cp: target '/a' is not a directory\n")
}

func TestCpNoTargetDirectory(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "A", 0o644)
	b.FS.MkdirAll("/d")
	want(t, b.Run(cpTool{}, "", "-T", "/a", "/d"), 1, "", "cp: cannot overwrite directory '/d' with non-directory\n")
	want(t, b.Run(cpTool{}, "", "-T", "/a", "/d", "/e"), 1, "",
		"cp: extra operand '/e'\nTry 'cp --help' for more information.\n")
	want(t, b.Run(cpTool{}, "", "-T", "-t", "/d", "/a"), 1, "",
		"cp: cannot combine --target-directory (-t) and --no-target-directory (-T)\nTry 'cp --help' for more information.\n")
}

func TestCpOperandErrors(t *testing.T) {
	b := coretest.NewBench()
	want(t, b.Run(cpTool{}, ""), 1, "", "cp: missing file operand\nTry 'cp --help' for more information.\n")
	want(t, b.Run(cpTool{}, "", "/a"), 1, "",
		"cp: missing destination file operand after '/a'\nTry 'cp --help' for more information.\n")
	want(t, b.Run(cpTool{}, "", "/nope", "/x"), 1, "", "cp: cannot stat '/nope': No such file or directory\n")
	if r := b.Run(cpTool{}, "", "-Z", "/a", "/b"); r.Status != 2 {
		t.Fatalf("a bad option: %d", r.Status)
	}
}

func TestCpDirectoryNeedsRecursive(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/src/f", "x", 0o644)
	want(t, b.Run(cpTool{}, "", "/src", "/dst"), 1, "", "cp: -r not specified; omitting directory '/src'\n")
	wantStatus(t, b.Run(cpTool{}, "", "-R", "/src", "/dst"), 0)
	if b.FS.Content("/dst/f") != "x" {
		t.Fatal("the recursive copy")
	}
}

func TestCpRecursiveTree(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/s/a/f", "1", 0o600)
	b.FS.WriteFile("/s/g", "2", 0o644)
	_ = b.FS.Chmod("/s/a", 0o750)
	r := b.Run(cpTool{}, "", "-rv", "/s", "/t")
	want(t, r, 0, "'/s' -> '/t'\n'/s/a' -> '/t/a'\n'/s/a/f' -> '/t/a/f'\n'/s/g' -> '/t/g'\n", "")
	if b.FS.Content("/t/a/f") != "1" || modeOf(t, b, "/t/a") != 0o750 || modeOf(t, b, "/t/a/f") != 0o600 {
		t.Fatal("the tree")
	}
	wantStatus(t, b.Run(cpTool{}, "", "-r", "/s", "/t"), 0)
	if b.FS.Content("/t/s/g") != "2" {
		t.Fatal("an existing directory is copied into")
	}
}

func TestCpSymlinks(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "F", 0o644)
	_ = b.FS.Symlink("/f", "/l")
	wantStatus(t, b.Run(cpTool{}, "", "/l", "/followed"), 0)
	if isSymlink(lstat(t, b, "/followed")) || b.FS.Content("/followed") != "F" {
		t.Fatal("a plain cp follows the link")
	}
	for _, opt := range []string{"-P", "-d", "-a"} {
		dst := "/kept" + opt
		wantStatus(t, b.Run(cpTool{}, "", opt, "/l", dst), 0)
		if target, err := b.FS.Readlink(dst); err != nil || target != "/f" {
			t.Fatalf("%s: %q %v", opt, target, err)
		}
	}
	b.FS.MkdirAll("/tree")
	_ = b.FS.Symlink("../f", "/tree/l")
	wantStatus(t, b.Run(cpTool{}, "", "-r", "/tree", "/copy"), 0)
	if target, _ := b.FS.Readlink("/copy/l"); target != "../f" {
		t.Fatal("-r copies a link as a link")
	}
	wantStatus(t, b.Run(cpTool{}, "", "-rL", "/tree", "/deref"), 0)
	if isSymlink(lstat(t, b, "/deref/l")) {
		t.Fatal("-L follows links in the tree")
	}
}

func TestCpPreserve(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o751)
	_ = b.FS.Chmod("/a", toFileMode(0o4751))
	_ = b.FS.Chown("/a", 1000, 100)
	old := time.Date(2001, 2, 3, 4, 5, 6, 0, time.UTC)
	_ = b.FS.Chtimes("/a", old, old)
	wantStatus(t, b.Run(cpTool{}, "", "-p", "/a", "/p"), 0)
	m := metaOf(t, b, "/p")
	if modeOf(t, b, "/p") != 0o4751 || m.UID != 1000 || m.GID != 100 || !lstat(t, b, "/p").ModTime().Equal(old) {
		t.Fatalf("-p: %o %+v", modeOf(t, b, "/p"), m)
	}
	wantStatus(t, b.Run(cpTool{}, "", "--preserve=timestamps", "/a", "/q"), 0)
	if metaOf(t, b, "/q").UID != 0 || !lstat(t, b, "/q").ModTime().Equal(old) {
		t.Fatal("--preserve=timestamps")
	}
	wantStatus(t, b.Run(cpTool{}, "", "--preserve", "/a", "/r"), 0)
	if metaOf(t, b, "/r").UID != 1000 {
		t.Fatal("a bare --preserve")
	}
	r := b.Run(cpTool{}, "", "--preserve=colour", "/a", "/s")
	if r.Status != 2 || r.Err != "cp: invalid argument 'colour' for '--preserve'\nTry 'cp --help' for more information.\n" {
		t.Fatalf("%+v", r)
	}
}

func TestCpNoClobberUpdateForce(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "new", 0o644)
	b.FS.WriteFile("/b", "old", 0o644)
	wantStatus(t, b.Run(cpTool{}, "", "-n", "/a", "/b"), 0)
	if b.FS.Content("/b") != "old" {
		t.Fatal("-n overwrote")
	}
	later := b.FS.Now.Add(time.Hour)
	_ = b.FS.Chtimes("/b", later, later)
	wantStatus(t, b.Run(cpTool{}, "", "-u", "/a", "/b"), 0)
	if b.FS.Content("/b") != "old" {
		t.Fatal("-u copied over a newer file")
	}
	wantStatus(t, b.Run(cpTool{}, "", "-f", "/a", "/b"), 0)
	if b.FS.Content("/b") != "new" {
		t.Fatal("-f")
	}
}

func TestCpSameFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	_ = b.FS.Link("/a", "/h")
	want(t, b.Run(cpTool{}, "", "/a", "/h"), 1, "", "cp: '/a' and '/h' are the same file\n")
	want(t, b.Run(cpTool{}, "", "/a", "/a"), 1, "", "cp: '/a' and '/a' are the same file\n")
	if b.FS.Content("/a") != "x" {
		t.Fatal("the file was truncated")
	}
}

func TestCpHardAndSymbolicLinks(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	wantStatus(t, b.Run(cpTool{}, "", "-l", "/a", "/h"), 0)
	if !sameFile(lstat(t, b, "/a"), lstat(t, b, "/h")) {
		t.Fatal("-l")
	}
	wantStatus(t, b.Run(cpTool{}, "", "-s", "/a", "/s"), 0)
	if target, _ := b.FS.Readlink("/s"); target != "/a" {
		t.Fatal("-s")
	}
	b.Run(mkdirTool{}, "", "/d")
	want(t, b.Run(cpTool{}, "", "-s", "a", "/d/s"), 1, "",
		"cp: '/d/s': can make relative symbolic links only in current directory\n")
	b.FS.WriteFile("/other", "o", 0o644)
	want(t, b.Run(cpTool{}, "", "-l", "/a", "/other"), 1, "",
		"cp: cannot create hard link '/other' to '/a': File exists\n")
}

func TestCpDanglingDestination(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	_ = b.FS.Symlink("/nowhere", "/l")
	want(t, b.Run(cpTool{}, "", "/a", "/l"), 1, "", "cp: not writing through dangling symlink '/l'\n")
	if b.FS.Exists("/nowhere") {
		t.Fatal("wrote through the link")
	}
}

func TestCpRespectsContext(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x", 0o644)
	c := copier{ctx: canceled(), env: envOf(b), name: "cp"}
	if c.writeCopy("/a", "/b", lstat(t, b, "/a")) != 1 {
		t.Fatal("a canceled copy succeeded")
	}
}
