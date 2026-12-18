package shell

import (
	"context"
	"io/fs"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

// writeLines makes dir/name with lines one to n, "l1\n" … "ln\n".
func writeLines(t *testing.T, dir, name string, n int) {
	t.Helper()
	var b strings.Builder
	for i := 1; i <= n; i++ {
		b.WriteString("l" + strconv.Itoa(i) + "\n")
	}
	if err := os.WriteFile(filepath.Join(dir, name), []byte(b.String()), 0o600); err != nil {
		t.Fatal(err)
	}
}

func TestHeadAndTailOfFiles(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "f", 30)
	cases := map[string]string{
		"head f":              "l1\nl2\nl3\nl4\nl5\nl6\nl7\nl8\nl9\nl10\n",
		"head -n 2 f":         "l1\nl2\n",
		"head -n2 f":          "l1\nl2\n",
		"head -3 f":           "l1\nl2\nl3\n",
		"head -c 4 f":         "l1\nl",
		"head -n 0 f":         "",
		"tail -n 2 f":         "l29\nl30\n",
		"tail -2 f":           "l29\nl30\n",
		"tail -n +29 f":       "l29\nl30\n",
		"tail +30 f":          "l30\n",
		"tail -c 4 f":         "l30\n",
		"tail -c +104 f":      "l29\nl30\n",
		"tail -n 0 f":         "",
		"tail -n 100 f":       readAll(t, dir, "f"),
		"cat f | tail -2":     "l29\nl30\n",
		"cat f | tail -c 4":   "l30\n",
		"cat f | head -2":     "l1\nl2\n",
		"cat f | tail -n +30": "l30\n",
		"tail -n 1 - < f":     "l30\n",
	}
	for line, want := range cases {
		out, errOut, st := run(t, dir, line)
		if st != 0 || out != want {
			t.Errorf("%s: %q (status %d, %q), want %q", line, out, st, errOut, want)
		}
	}
}

func readAll(t *testing.T, dir, name string) string {
	t.Helper()
	b, err := os.ReadFile(filepath.Join(dir, name))
	if err != nil {
		t.Fatal(err)
	}
	return string(b)
}

func TestHeadAndTailHeaders(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "a", 3)
	writeLines(t, dir, "b", 3)
	cases := map[string]string{
		"head -n 1 a b":    "==> a <==\nl1\n\n==> b <==\nl1\n",
		"tail -n 1 a b":    "==> a <==\nl3\n\n==> b <==\nl3\n",
		"head -q -n 1 a b": "l1\nl1\n",
		"head -v -n 1 a":   "==> a <==\nl1\n",
	}
	for line, want := range cases {
		if out, _, st := run(t, dir, line); st != 0 || out != want {
			t.Errorf("%s: %q (status %d), want %q", line, out, st, want)
		}
	}
}

func TestHeadAndTailRefuse(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "a", 3)
	cases := map[string]string{
		"head -n x a": "invalid number", "tail -n -3 a": "invalid number", "head -n": "option needs a number",
		"head -f a": "unknown option", "tail -z a": "unknown option", "tail missing": "missing",
	}
	for line, want := range cases {
		_, errOut, st := run(t, dir, line)
		if st != 1 || !strings.Contains(errOut, want) {
			t.Errorf("%s: status %d, %q; want 1 and %q", line, st, errOut, want)
		}
	}
	if out, _, st := run(t, dir, "head -n 1 missing a"); st != 1 || out != "==> a <==\nl1\n" {
		t.Errorf("a missing file stops the rest: %q %d", out, st)
	}
}

func TestHeadStopsReadingAnEndlessPipe(t *testing.T) {
	out, _, st := run(t, t.TempDir(), "while :; do echo y; done | head -n 2")
	if st != 0 || out != "y\ny\n" {
		t.Fatalf("%q %d", out, st)
	}
}

func TestClearPrintsTheClearSequence(t *testing.T) {
	if out, _, st := run(t, t.TempDir(), "clear"); st != 0 || out != clearScreen {
		t.Fatalf("%q %d", out, st)
	}
}

func TestTailFollowPrintsWhatIsAdded(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "log", 2)
	s := osShell(dir, nil, "")
	o, _ := parseTextArgs([]string{"-f", "log"}, true)
	out := &lockedBuilder{}
	f := newTailFollower(s, out, o)
	path := filepath.Join(dir, "log")
	appendTo(t, path, "l3\n")
	if err := f.poll(); err != nil || out.String() != "l3\n" {
		t.Fatalf("appended: %q %v", out.String(), err)
	}
	if err := os.WriteFile(path, []byte("new\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := f.poll(); err != nil || out.String() != "l3\nnew\n" {
		t.Fatalf("truncated: %q %v", out.String(), err)
	}
	_ = os.Remove(path)
	if err := f.poll(); err != nil || out.String() != "l3\nnew\n" {
		t.Fatalf("removed: %q %v", out.String(), err)
	}
}

func TestTailFollowHeadersNameTheFileThatGrew(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "a", 1)
	writeLines(t, dir, "b", 1)
	o, _ := parseTextArgs([]string{"-f", "a", "b"}, true)
	out := &lockedBuilder{}
	f := newTailFollower(osShell(dir, nil, ""), out, o)
	appendTo(t, filepath.Join(dir, "a"), "more\n")
	_ = f.poll()
	if out.String() != "\n==> a <==\nmore\n" {
		t.Fatalf("%q", out.String())
	}
}

func TestTailFollowStopsOnInterrupt(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "log", 1)
	s := osShell(dir, nil, "")
	ctx, cancel := context.WithCancel(context.Background())
	s.ctx, s.cancel = ctx, cancel
	o, _ := parseTextArgs([]string{"-f", "log"}, true)
	done := make(chan int)
	go func() { done <- s.followFiles(&lockedBuilder{}, o) }()
	cancel()
	select {
	case st := <-done:
		if st == 0 {
			t.Fatalf("an interrupted tail -f returned %d", st)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("tail -f did not stop")
	}
}

// appendTo adds text to the end of the file at path.
func appendTo(t *testing.T, path, text string) {
	t.Helper()
	f, err := os.OpenFile(path, os.O_APPEND|os.O_WRONLY, 0) // #nosec G304 -- a test file
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = f.Close() }()
	if _, err := f.WriteString(text); err != nil {
		t.Fatal(err)
	}
}

func TestTailFollowOfStandardInputReturns(t *testing.T) {
	s := osShell(t.TempDir(), nil, "")
	o, _ := parseTextArgs([]string{"-f"}, true)
	if st := s.followFiles(&lockedBuilder{}, o); st != 0 {
		t.Fatalf("%d", st)
	}
}

// fakeFile is a regularFile whose positioned reads can be refused, as a
// /proc file's are.
type fakeFile struct {
	*strings.Reader
	size         int64
	positionless bool
}

func (f fakeFile) ReadAt(p []byte, off int64) (int, error) {
	if f.positionless {
		return 0, syscall.ESPIPE
	}
	return f.Reader.ReadAt(p, off)
}

func (f fakeFile) Stat() (fs.FileInfo, error) { return fakeInfo{size: f.size}, nil }

type fakeInfo struct{ size int64 }

func (fakeInfo) Name() string       { return "f" }
func (i fakeInfo) Size() int64      { return i.size }
func (fakeInfo) Mode() fs.FileMode  { return 0o644 }
func (fakeInfo) ModTime() time.Time { return time.Time{} }
func (fakeInfo) IsDir() bool        { return false }
func (fakeInfo) Sys() any           { return nil }

func TestTailOfAFileWithoutPositionsReadsItThrough(t *testing.T) {
	text := "a\nb\nc\n"
	for _, f := range []fakeFile{
		{Reader: strings.NewReader(text), size: int64(len(text)), positionless: true},
		{Reader: strings.NewReader(text), size: 0},
		{Reader: strings.NewReader(text), size: int64(len(text))},
	} {
		var out strings.Builder
		if err := tailOf(&out, f, textOptions{count: 2}); err != nil || out.String() != "b\nc\n" {
			t.Errorf("positionless=%v size=%d: %q %v", f.positionless, f.size, out.String(), err)
		}
	}
}

func TestAWriteErrorIsReportedAsOne(t *testing.T) {
	dir := t.TempDir()
	writeLines(t, dir, "f", 3)
	_, errOut, st := run(t, dir, "head f f >&-")
	if st != 1 || !strings.Contains(errOut, "write error") || strings.Contains(errOut, "f:") {
		t.Fatalf("status %d, %q", st, errOut)
	}
}
