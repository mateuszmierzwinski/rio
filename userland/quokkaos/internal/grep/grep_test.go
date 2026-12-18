package grep

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// fruit is the fixture most tests search.
const fruit = "apple\nBanana\ncherry\napple pie\npineapple\ndate\n"

// grepCase is one command line and what it must print and return.
type grepCase struct {
	name   string
	stdin  string
	args   []string
	out    string
	status int
}

// runGrep runs the named tool on a bench holding /f (fruit) and /g.
func runGrep(t *testing.T, tool, stdin string, args ...string) coretest.Result {
	t.Helper()
	b := coretest.NewBench()
	b.FS.WriteFile("/f", fruit, 0o644)
	b.FS.WriteFile("/g", "kiwi\napple\n", 0o644)
	return b.Run(Tools()[tool], stdin, args...)
}

// checkCases runs each case through grep and compares output and status.
func checkCases(t *testing.T, cases []grepCase) {
	t.Helper()
	for _, c := range cases {
		r := runGrep(t, "grep", c.stdin, c.args...)
		if r.Out != c.out || r.Status != c.status {
			t.Errorf("%s: got %q status %d (err %q), want %q status %d", c.name, r.Out, r.Status, r.Err, c.out, c.status)
		}
	}
}

func TestPatternsAndMatching(t *testing.T) {
	checkCases(t, []grepCase{
		{"basic", "", []string{"apple", "/f"}, "apple\napple pie\npineapple\n", 0},
		{"none", "", []string{"zzz", "/f"}, "", 1},
		{"ignore case", "", []string{"-i", "banana", "/f"}, "Banana\n", 0},
		{"y is i", "", []string{"-y", "BANANA", "/f"}, "Banana\n", 0},
		{"no-ignore-case last", "", []string{"-i", "--no-ignore-case", "banana", "/f"}, "", 1},
		{"word", "", []string{"-w", "apple", "/f"}, "apple\napple pie\n", 0},
		{"line", "", []string{"-x", "apple", "/f"}, "apple\n", 0},
		{"invert", "", []string{"-v", "a", "/f"}, "cherry\n", 0},
		{"bre anchors", "", []string{"^a.*e$", "/f"}, "apple\napple pie\n", 0},
		{"bre plus literal", "a+b\n", []string{"a+b"}, "a+b\n", 0},
		{"ere", "", []string{"-E", "^(date|cherry)$", "/f"}, "cherry\ndate\n", 0},
		{"fixed", "a.c\nabc\n", []string{"-F", "a.c"}, "a.c\n", 0},
		{"several -e", "", []string{"-e", "date", "-e", "kiwi", "/f", "/g"}, "/f:date\n/g:kiwi\n", 0},
		{"newline patterns", "", []string{"date\ncherry", "/f"}, "cherry\ndate\n", 0},
		{"pattern like an option", "-5\nx\n", []string{"-e", "-5"}, "-5\n", 0},
		{"after --", "-v\nx\n", []string{"--", "-v"}, "-v\n", 0},
		{"empty pattern", "a\n\nb\n", []string{""}, "a\n\nb\n", 0},
		{"last line without newline", "abc", []string{"b"}, "abc\n", 0},
	})
}

func TestEgrepAndFgrep(t *testing.T) {
	if r := runGrep(t, "egrep", "ab\naab\nb\n", "a+b"); r.Out != "ab\naab\n" || r.Status != 0 {
		t.Errorf("egrep %+v", r)
	}
	if r := runGrep(t, "fgrep", "a+b\naab\n", "a+b"); r.Out != "a+b\n" {
		t.Errorf("fgrep %+v", r)
	}
	if r := runGrep(t, "fgrep", "a+b\naab\n", "-G", "a\\+b"); r.Out != "aab\n" {
		t.Errorf("fgrep -G %+v", r)
	}
}

func TestPatternFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/p", "date\ncherry\n", 0o644)
	b.FS.WriteFile("/empty", "", 0o644)
	b.FS.WriteFile("/f", fruit, 0o644)
	g := Tools()["grep"]
	if r := b.Run(g, "", "-f", "/p", "/f"); r.Out != "cherry\ndate\n" {
		t.Errorf("-f %+v", r)
	}
	if r := b.Run(g, "", "-f", "/empty", "/f"); r.Out != "" || r.Status != 1 {
		t.Errorf("-f empty %+v", r)
	}
	if r := b.Run(g, "", "-v", "-f", "/empty", "/f"); r.Out != fruit {
		t.Errorf("-v -f empty %+v", r)
	}
	if r := b.Run(g, "date\n", "-f", "-", "/f"); r.Out != "date\n" {
		t.Errorf("-f - %+v", r)
	}
	if r := b.Run(g, "", "-f", "/nope", "/f"); r.Status != 2 || r.Err != "grep: /nope: No such file or directory\n" {
		t.Errorf("-f missing %+v", r)
	}
}

func TestOutputModes(t *testing.T) {
	checkCases(t, []grepCase{
		{"count", "", []string{"-c", "apple", "/f"}, "3\n", 0},
		{"count zero", "", []string{"-c", "zzz", "/f"}, "0\n", 1},
		{"count names", "", []string{"-c", "apple", "/f", "/g"}, "/f:3\n/g:1\n", 0},
		{"files with", "", []string{"-l", "kiwi", "/f", "/g"}, "/g\n", 0},
		{"files without", "", []string{"-L", "kiwi", "/f", "/g"}, "/f\n", 0},
		{"files without none", "", []string{"-L", "apple", "/f", "/g"}, "", 1},
		{"only", "", []string{"-o", "p*le", "/f"}, "pple\npple\npple\n", 0},
		{"only several", "abcabc\n", []string{"-o", "b"}, "b\nb\n", 0},
		{"only with -b", "xxab ab\n", []string{"-ob", "ab"}, "2:ab\n5:ab\n", 0},
		{"quiet", "", []string{"-q", "apple", "/f"}, "", 0},
		{"quiet none", "", []string{"-q", "zzz", "/f"}, "", 1},
		{"numbers", "", []string{"-n", "date", "/f"}, "6:date\n", 0},
		{"byte offset", "", []string{"-b", "cherry", "/f"}, "13:cherry\n", 0},
		{"with filename", "", []string{"-H", "date", "/f"}, "/f:date\n", 0},
		{"no filename", "", []string{"-h", "kiwi", "/f", "/g"}, "kiwi\n", 0},
		{"label", "x\n", []string{"-H", "--label=in", "x"}, "in:x\n", 0},
		{"stdin name", "x\n", []string{"-H", "x", "-"}, "(standard input):x\n", 0},
		{"max count", "", []string{"-m", "2", "apple", "/f"}, "apple\napple pie\n", 0},
		{"max count zero", "", []string{"-m", "0", "apple", "/f"}, "", 1},
		{"null names", "", []string{"-lZ", "kiwi", "/f", "/g"}, "/g\x00", 0},
		{"null after name", "", []string{"-Z", "kiwi", "/f", "/g"}, "/g\x00kiwi\n", 0},
		{"null data", "a\x00b\x00a2", []string{"-z", "a"}, "a\x00a2\x00", 0},
		{"initial tab", "", []string{"-T", "-n", "date", "/f"}, "6:\tdate\n", 0},
		{"color accepted", "", []string{"--color=always", "date", "/f"}, "date\n", 0},
		{"bare color", "", []string{"--color", "date", "/f"}, "date\n", 0},
		{"line buffered", "", []string{"--line-buffered", "date", "/f"}, "date\n", 0},
	})
}

func TestContext(t *testing.T) {
	in := "1\n2\nx3\n4\n5\n6\n7\nx8\n9\n"
	checkCases(t, []grepCase{
		{"after", in, []string{"-A", "1", "x"}, "x3\n4\n--\nx8\n9\n", 0},
		{"before", in, []string{"-B", "1", "x"}, "2\nx3\n--\n7\nx8\n", 0},
		{"context num", in, []string{"-n", "-C", "1", "x"}, "2-2\n3:x3\n4-4\n--\n7-7\n8:x8\n9-9\n", 0},
		{"-NUM", in, []string{"-2", "x"}, "1\n2\nx3\n4\n5\n6\n7\nx8\n9\n", 0},
		{"-A over -C", in, []string{"-C", "2", "-A", "0", "x"}, "1\n2\nx3\n--\n6\n7\nx8\n", 0},
		{"max with trailing", in, []string{"-m1", "-A2", "x"}, "x3\n4\n5\n", 0},
		{"bad context", in, []string{"-A", "-3", "x"}, "", 2},
	})
}

func TestContextAcrossFiles(t *testing.T) {
	r := runGrep(t, "grep", "", "-A1", "apple", "/g", "/f")
	if r.Out != "/g:apple\n--\n/f:apple\n/f-Banana\n--\n/f:apple pie\n/f:pineapple\n/f-date\n" {
		t.Errorf("got %q", r.Out)
	}
}

func TestErrorsAndStatus(t *testing.T) {
	r := runGrep(t, "grep", "", "apple", "/nope", "/f")
	if r.Status != 2 || r.Out != "/f:apple\n/f:apple pie\n/f:pineapple\n" || r.Err != "grep: /nope: No such file or directory\n" {
		t.Errorf("missing file %+v", r)
	}
	if r := runGrep(t, "grep", "", "-s", "apple", "/nope"); r.Status != 2 || r.Err != "" {
		t.Errorf("-s %+v", r)
	}
	if r := runGrep(t, "grep", "", "-q", "apple", "/nope", "/f"); r.Status != 0 {
		t.Errorf("-q with an error %+v", r)
	}
	if r := runGrep(t, "grep", "", "-k", "x"); r.Status != 2 {
		t.Errorf("bad option %+v", r)
	}
}

func TestUsageAndPatternErrors(t *testing.T) {
	if r := runGrep(t, "grep", ""); r.Status != 2 || !strings.HasPrefix(r.Err, "Usage: grep") {
		t.Errorf("no pattern %+v", r)
	}
	if r := runGrep(t, "grep", "", "-P", "x"); r.Status != 2 || !strings.Contains(r.Err, "not supported") {
		t.Errorf("-P %+v", r)
	}
	if r := runGrep(t, "grep", "", "a[b", "/f"); r.Status != 2 || r.Err == "" {
		t.Errorf("bad pattern %+v", r)
	}
	if r := runGrep(t, "grep", "", "--binary-files=odd", "x"); r.Status != 2 {
		t.Errorf("binary-files %+v", r)
	}
	if r := runGrep(t, "grep", "", "--color=purple", "x"); r.Status != 2 {
		t.Errorf("color %+v", r)
	}
	if r := runGrep(t, "grep", "", "x", "/tmp"); r.Status != 2 || r.Err != "grep: /tmp: Is a directory\n" {
		t.Errorf("directory %+v", r)
	}
}

func TestBinaryFiles(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/bin1", "text\x00more\nmatch\n", 0o644)
	b.FS.WriteFile("/late", "match one\n"+strings.Repeat("x", 40<<10)+"\nmatch \x00two\n", 0o644)
	g := Tools()["grep"]
	cases := map[string][]string{
		"Binary file /bin1 matches\n":            {"match", "/bin1"},
		"match\n":                                {"-a", "match", "/bin1"},
		"match\n ":                               {"--binary-files=text", "match", "/bin1"},
		"":                                       {"-I", "match", "/bin1"},
		"1\n":                                    {"-c", "match", "/bin1"},
		"match one\nBinary file /late matches\n": {"match", "/late"},
	}
	for want, args := range cases {
		want = strings.TrimSuffix(want, " ")
		if r := b.Run(g, "", args...); r.Out != want {
			t.Errorf("%v: got %q want %q", args, r.Out, want)
		}
	}
	if r := b.Run(g, "", "-I", "match", "/bin1"); r.Status != 1 {
		t.Errorf("-I status %d", r.Status)
	}
}

// treeCase is a recursive search and what it must print.
type treeCase struct {
	args []string
	want string
}

// treeBench is a bench with a small tree under /d (and a link in it).
func treeBench(t *testing.T) *coretest.Bench {
	t.Helper()
	b := coretest.NewBench()
	b.FS.WriteFile("/d/a.txt", "hit\n", 0o644)
	b.FS.WriteFile("/d/sub/b.c", "hit\n", 0o644)
	b.FS.WriteFile("/d/skip/c.txt", "hit\n", 0o644)
	b.FS.WriteFile("/other/e.txt", "hit\n", 0o644)
	if err := b.FS.Symlink("/other", "/d/link"); err != nil {
		t.Fatal(err)
	}
	return b
}

func TestRecursion(t *testing.T) {
	b := treeBench(t)
	g := Tools()["grep"]
	cases := []treeCase{
		{[]string{"-r", "hit", "/d"}, "/d/a.txt:hit\n/d/skip/c.txt:hit\n/d/sub/b.c:hit\n"},
		{[]string{"-R", "hit", "/d"}, "/d/a.txt:hit\n/d/link/e.txt:hit\n/d/skip/c.txt:hit\n/d/sub/b.c:hit\n"},
		{[]string{"-r", "hit", "/d/link"}, "/d/link/e.txt:hit\n"},
		{[]string{"-r", "--include=*.c", "hit", "/d"}, "/d/sub/b.c:hit\n"},
		{[]string{"-r", "--exclude=*.c", "hit", "/d"}, "/d/a.txt:hit\n/d/skip/c.txt:hit\n"},
		{[]string{"-r", "--exclude-dir=skip", "hit", "/d"}, "/d/a.txt:hit\n/d/sub/b.c:hit\n"},
		{[]string{"-rh", "hit", "/d/sub"}, "hit\n"},
		{[]string{"-r", "hit", "/d/a.txt"}, "/d/a.txt:hit\n"}, // GNU names it under -r even alone
		{[]string{"-rl", "hit", "/d/"}, "/d/a.txt\n/d/skip/c.txt\n/d/sub/b.c\n"},
	}
	for _, c := range cases {
		if r := b.Run(g, "", c.args...); r.Out != c.want || r.Status != 0 {
			t.Errorf("%v: got %q (%q) want %q", c.args, r.Out, r.Err, c.want)
		}
	}
}

func TestRecursionWorkingDirectory(t *testing.T) {
	b := treeBench(t)
	b.FS.Cwd = "/d/sub"
	if r := b.Run(Tools()["grep"], "", "-r", "hit"); r.Out != "b.c:hit\n" {
		t.Errorf("got %+v", r)
	}
	if r := b.Run(Tools()["grep"], "", "-r", "hit", "."); r.Out != "./b.c:hit\n" {
		t.Errorf("got %+v", r)
	}
}

func TestRecursiveNamesEvenASingleFile(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "hit\n", 0o644)
	if r := b.Run(Tools()["grep"], "", "-r", "hit", "/f"); r.Out != "/f:hit\n" {
		t.Fatalf("%q %q", r.Out, r.Err)
	}
}
