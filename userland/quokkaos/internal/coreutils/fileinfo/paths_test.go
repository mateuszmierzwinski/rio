package fileinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// pathBench is /a/b/file, a link /a/up -> b, /abs -> /a/b/file, a
// dangling link /a/dangle -> missing, and the working directory /a.
func pathBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/a/b/file", "x", 0o644)
	_ = b.FS.Symlink("b", "/a/up")
	_ = b.FS.Symlink("/a/b/file", "/abs")
	_ = b.FS.Symlink("missing", "/a/dangle")
	b.FS.Cwd = "/a"
	return b
}

func TestReadlinkTarget(t *testing.T) {
	b := pathBench()
	expect(t, run(b, "readlink", "/abs"), 0, "/a/b/file\n")
	expect(t, run(b, "readlink", "-n", "up"), 0, "b")
	expect(t, run(b, "readlink", "-z", "up", "/abs"), 0, "b\x00/a/b/file\x00")
	r := run(b, "readlink", "-n", "up", "/abs")
	expect(t, r, 0, "b\n/a/b/file\n")
	if r.Err == "" {
		t.Error("no warning for -n with several operands")
	}
}

func TestReadlinkNotALinkIsSilentUnlessVerbose(t *testing.T) {
	b := pathBench()
	if r := run(b, "readlink", "/a/b/file"); r.Status != 1 || r.Out != "" || r.Err != "" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "readlink", "-v", "/a/b/file"); r.Status != 1 || r.Err != "readlink: /a/b/file: Invalid argument\n" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "readlink"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
}

func TestReadlinkCanonicalModes(t *testing.T) {
	b := pathBench()
	expect(t, run(b, "readlink", "-f", "up/./../up/file"), 0, "/a/b/file\n")
	expect(t, run(b, "readlink", "-f", "dangle"), 0, "/a/missing\n")
	expect(t, run(b, "readlink", "-f", "nodir/x"), 1, "")
	expect(t, run(b, "readlink", "-e", "dangle"), 1, "")
	expect(t, run(b, "readlink", "-m", "nodir/x/../y"), 0, "/a/nodir/y\n")
	expect(t, run(b, "readlink", "-e", "/abs"), 0, "/a/b/file\n")
}

func TestRealpath(t *testing.T) {
	b := pathBench()
	expect(t, run(b, "realpath", "up/file", "/abs"), 0, "/a/b/file\n/a/b/file\n")
	expect(t, run(b, "realpath", "-s", "up/file"), 0, "/a/up/file\n")
	expect(t, run(b, "realpath", "-m", "x/y"), 0, "/a/x/y\n")
	expect(t, run(b, "realpath", "--relative-to=/a/b", "/abs", "/a", "/a/b"), 0, "file\n..\n.\n")
	expect(t, run(b, "realpath", "-z", "."), 0, "/a\x00")
	r := run(b, "realpath", "-e", "dangle", "/abs")
	expect(t, r, 1, "/a/b/file\n")
	if r.Err != "realpath: dangle: No such file or directory\n" {
		t.Fatalf("%q", r.Err)
	}
	if r := run(b, "realpath", "/a/b/file/x"); r.Status != 1 || r.Err != "realpath: /a/b/file/x: Not a directory\n" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "realpath"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
}

func TestBasename(t *testing.T) {
	b := coretest.NewBench()
	expect(t, run(b, "basename", "/usr/lib/"), 0, "lib\n")
	expect(t, run(b, "basename", "/usr/lib/libc.so", ".so"), 0, "libc\n")
	expect(t, run(b, "basename", "x.so", "x.so"), 0, "x.so\n")
	expect(t, run(b, "basename", "-a", "/a/b", "c/d/"), 0, "b\nd\n")
	expect(t, run(b, "basename", "-s", ".c", "a.c", "b.c"), 0, "a\nb\n")
	expect(t, run(b, "basename", "-z", "/"), 0, "/\x00")
	if r := run(b, "basename"); r.Status != 2 || r.Err != "basename: missing operand\n" {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "basename", "a", "b", "c"); r.Status != 2 || r.Err != "basename: extra operand 'c'\n" {
		t.Fatalf("%+v", r)
	}
}

func TestDirname(t *testing.T) {
	b := coretest.NewBench()
	expect(t, run(b, "dirname", "/usr/lib/", "a", "/", "a/b//c//", "//x"), 0, "/usr\n.\n/\na/b\n/\n")
	expect(t, run(b, "dirname", "-z", "a/b"), 0, "a\x00")
	if r := run(b, "dirname"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
}

func TestPwd(t *testing.T) {
	b := pathBench()
	b.FS.Cwd = "/a/b"
	expect(t, run(b, "pwd"), 0, "/a/b\n")
	b.Environ = append(b.Environ, "PWD=/a/up")
	expect(t, run(b, "pwd", "-L"), 0, "/a/up\n")
	expect(t, run(b, "pwd", "-L", "-P"), 0, "/a/b\n")
	b.Environ = append(b.Environ, "PWD=/a/../a/up")
	expect(t, run(b, "pwd", "-L"), 0, "/a/b\n")
	b.Environ = append(b.Environ, "PWD=/tmp")
	expect(t, run(b, "pwd", "-L"), 0, "/a/b\n")
	if r := run(b, "pwd", "-x"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "pwd", "extra"); r.Status != 0 || r.Err == "" {
		t.Fatalf("%+v", r)
	}
}
