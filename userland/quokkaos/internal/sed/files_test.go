package sed

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// benchWith is a bench holding the given files.
func benchWith(files map[string]string) *coretest.Bench {
	b := coretest.NewBench()
	for name, text := range files {
		b.FS.WriteFile(name, text, 0o644)
	}
	return b
}

// expectFile fails t when name does not hold want.
func expectFile(t *testing.T, b *coretest.Bench, name, want string) {
	t.Helper()
	if !b.FS.Exists(name) {
		t.Errorf("%s missing", name)
		return
	}
	if got := b.FS.Content(name); got != want {
		t.Errorf("%s: %q, want %q", name, got, want)
	}
}

func TestFilesAsOneStream(t *testing.T) {
	b := benchWith(map[string]string{"/a": "1\n2\n", "/b": "3\n4\n"})
	if r := b.Run(sedTool{}, "", "-n", "$p;2p", "/a", "/b"); r.Out != "2\n4\n" || r.Status != 0 {
		t.Errorf("one stream: %q %d", r.Out, r.Status)
	}
	if r := b.Run(sedTool{}, "", "-s", "-n", "$p;1p", "/a", "/b"); r.Out != "1\n2\n3\n4\n" {
		t.Errorf("-s: %q", r.Out)
	}
	if r := b.Run(sedTool{}, "", "F", "/a", "-"); r.Out != "/a\n1\n/a\n2\n" {
		t.Errorf("F: %q", r.Out)
	}
	if r := b.Run(sedTool{}, "x\n", "-s", "1F", "/a", "-"); r.Out != "/a\n1\n2\n-\nx\n" {
		t.Errorf("F -s: %q", r.Out)
	}
}

func TestInPlace(t *testing.T) {
	b := benchWith(map[string]string{"/w/a": "hello\n", "/w/b": "one\ntwo\n"})
	if r := b.Run(sedTool{}, "", "-i", "s/l/L/g;$s/$/!/", "/w/a", "/w/b"); r.Status != 0 || r.Out != "" {
		t.Fatalf("%d %q %q", r.Status, r.Out, r.Err)
	}
	expectFile(t, b, "/w/a", "heLLo!\n")
	expectFile(t, b, "/w/b", "one\ntwo!\n")
	if entries, _ := b.FS.ReadDir("/w"); len(entries) != 2 {
		t.Errorf("temporary files left: %d entries", len(entries))
	}
}

func TestInPlaceSuffixes(t *testing.T) {
	b := benchWith(map[string]string{"/w/a": "x\n"})
	b.FS.MkdirAll("/w/old")
	for _, c := range []struct{ arg, backup string }{
		{"-i.bak", "/w/a.bak"}, {"--in-place=.orig", "/w/a.orig"}, {"-iold/*", "old/a"}, {"-ibk_*", "/w/bk_a"},
	} {
		b.FS.Cwd = "/w"
		b.FS.WriteFile("/w/a", "x\n", 0o644)
		r := b.Run(sedTool{}, "", c.arg, "s/.*/&&/", "/w/a")
		if r.Status != 0 {
			t.Fatalf("%s: %d %q", c.arg, r.Status, r.Err)
		}
		expectFile(t, b, c.backup, "x\n")
		expectFile(t, b, "/w/a", "xx\n")
	}
}

func TestInPlaceOptionClusters(t *testing.T) {
	b := benchWith(map[string]string{"/a": "1\n2\n3\n"})
	if r := b.Run(sedTool{}, "", "-ni", "2p", "/a"); r.Status != 0 {
		t.Fatalf("%d %q", r.Status, r.Err)
	}
	expectFile(t, b, "/a", "2\n")
	b.FS.WriteFile("/a", "1\n2\n3\n", 0o644)
	if r := b.Run(sedTool{}, "", "-i", "-e", "2q", "/a"); r.Status != 0 {
		t.Fatalf("%d %q", r.Status, r.Err)
	}
	expectFile(t, b, "/a", "1\n2\n")
	if b.FS.Exists("/a.bak") {
		t.Error("a backup without a suffix")
	}
}

func TestInPlaceKeepsModeAndMissingNewline(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "x\ny", 0o640)
	if r := b.Run(sedTool{}, "", "-i", "s/y/z/", "/a"); r.Status != 0 {
		t.Fatal(r.Err)
	}
	expectFile(t, b, "/a", "x\nz")
	if fi, _ := b.FS.Stat("/a"); fi.Mode().Perm() != 0o640 {
		t.Errorf("mode %v", fi.Mode())
	}
}

func TestInPlaceRefusals(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/d")
	cases := []struct {
		args   []string
		status int
		err    string
	}{
		{[]string{"-i", "p"}, 1, "sed: no input files\n"},
		{[]string{"-i", "p", "/nosuch"}, 2, "sed: can't read /nosuch: No such file or directory\n"},
		{[]string{"-i", "p", "/d"}, 4, "sed: couldn't edit /d: not a regular file\n"},
		{[]string{"-i", "p", "-"}, 4, "sed: couldn't edit -: not a regular file\n"},
	}
	for _, c := range cases {
		if r := b.Run(sedTool{}, "", c.args...); r.Status != c.status || r.Err != c.err {
			t.Errorf("%q: %d %q", c.args, r.Status, r.Err)
		}
	}
}

func TestWriteFiles(t *testing.T) {
	b := benchWith(map[string]string{"/out": "old\n", "/never": "keep?\n"})
	r := b.Run(sedTool{}, "a\nb\nc\n", "-n", "/b/w /out\n/zzz/w /never\ns/c/C/w /sub\n1W /first")
	if r.Status != 0 || r.Out != "" {
		t.Fatalf("%d %q %q", r.Status, r.Out, r.Err)
	}
	expectFile(t, b, "/out", "b\n")
	expectFile(t, b, "/never", "")
	expectFile(t, b, "/sub", "C\n")
	expectFile(t, b, "/first", "a\n")
	if r := b.Run(sedTool{}, "a\n", "w /dev/stdout"); r.Out != "a\na\n" {
		t.Errorf("/dev/stdout: %q", r.Out)
	}
	if r := b.Run(sedTool{}, "a\n", "w /nodir/x"); r.Status != 4 ||
		r.Err != "sed: couldn't open file /nodir/x: No such file or directory\n" {
		t.Errorf("unwritable: %d %q", r.Status, r.Err)
	}
}

func TestReadFiles(t *testing.T) {
	b := benchWith(map[string]string{"/r": "R1\nR2\n", "/nonl": "Z"})
	cases := []sedCase{
		{"r", "a\nb\n", []string{"1r /r"}, "a\nR1\nR2\nb\n"},
		{"r missing", "a\n", []string{"r /nosuch"}, "a\n"},
		{"r then a", "a\n", []string{"r /r\na X"}, "a\nR1\nR2\nX\n"},
		{"R", "a\nb\nc\n", []string{"R /r"}, "a\nR1\nb\nR2\nc\n"},
		{"r without newline", "a\nb\n", []string{"r /nonl"}, "a\nZb\nZ"},
	}
	for _, c := range cases {
		if r := b.Run(sedTool{}, c.stdin, c.args...); r.Out != c.out {
			t.Errorf("%s: %q, want %q", c.name, r.Out, c.out)
		}
	}
}

func TestScriptFiles(t *testing.T) {
	b := benchWith(map[string]string{"/s.sed": "s/a/b/\n# comment\np\n", "/t.sed": "#n\n2p\n"})
	if r := b.Run(sedTool{}, "a\n", "-f", "/s.sed"); r.Out != "b\nb\n" {
		t.Errorf("-f: %q", r.Out)
	}
	if r := b.Run(sedTool{}, "1\n2\n", "-f", "/t.sed"); r.Out != "2\n" {
		t.Errorf("#n in file: %q", r.Out)
	}
	if r := b.Run(sedTool{}, "1\n2\n", "-e", "1d", "--file=/s.sed", "-e", "s/2/3/"); r.Out != "2\n3\n" {
		t.Errorf("mixed: %q", r.Out)
	}
	b.FS.WriteFile("/in", "x\n", 0o644)
	if r := b.Run(sedTool{}, "s/x/y/\n", "-f", "-", "/in"); r.Out != "y\n" {
		t.Errorf("-f -: %q %q", r.Out, r.Err)
	}
}

func TestUnbufferedAndPosixAccepted(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(sedTool{}, "a\n", "-u", "--posix", "-E", "s/(a)/<\\1>/"); r.Out != "<a>\n" || r.Status != 0 {
		t.Errorf("%q %d", r.Out, r.Status)
	}
}
