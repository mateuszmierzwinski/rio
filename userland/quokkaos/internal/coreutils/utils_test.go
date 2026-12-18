package coreutils_test

import (
	"errors"
	"io"
	"io/fs"
	"os"
	"strings"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func envOf(b *coretest.Bench, stdin string, out, errOut io.Writer) *coreutils.Env {
	return &coreutils.Env{Stdin: strings.NewReader(stdin), Stdout: out, Stderr: errOut, Environ: b.Environ, FS: b.FS, Sys: b.Sys}
}

func TestForEachInput(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a", "A", 0o644)
	var got, errOut strings.Builder
	st := coreutils.ForEachInput(envOf(b, "IN", io.Discard, &errOut), "cat", []string{"/a", "-", "/missing"},
		func(r io.Reader, file string) error {
			data, _ := io.ReadAll(r)
			got.WriteString(file + "=" + string(data) + ";")
			return nil
		})
	if st != 1 || got.String() != "/a=A;-=IN;" || errOut.String() != "cat: /missing: No such file or directory\n" {
		t.Fatalf("%d %q %q", st, got.String(), errOut.String())
	}
	got.Reset()
	if st := coreutils.ForEachInput(envOf(b, "IN", io.Discard, io.Discard), "cat", nil, func(r io.Reader, f string) error {
		got.WriteString(f)
		return nil
	}); st != 0 || got.String() != "-" {
		t.Fatal("no operands is standard input")
	}
}

func TestEachLine(t *testing.T) {
	var lines []string
	_ = coreutils.EachLine(strings.NewReader("a\n\nb"), func(l string, last bool) error {
		lines = append(lines, l+map[bool]string{true: "$", false: ""}[last])
		return nil
	})
	if strings.Join(lines, ",") != "a,,b$" {
		t.Fatalf("%v", lines)
	}
	stop := errors.New("stop")
	if err := coreutils.EachLine(strings.NewReader("a\nb\n"), func(string, bool) error { return stop }); !errors.Is(err, stop) {
		t.Fatal("fn's error was lost")
	}
}

func TestPasswdAndGroup(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/passwd", "root:x:0:0:root:/root:/bin/sh\nbad line\nbob:x:1000:100::/home/bob:/bin/sh\n", 0o644)
	b.FS.WriteFile("/etc/group", "root:x:0:\nusers:x:100:bob,eve\n", 0o644)
	env := envOf(b, "", io.Discard, io.Discard)
	if coreutils.UserName(env, 1000) != "bob" || coreutils.UserName(env, 7) != "7" || coreutils.GroupName(env, 100) != "users" {
		t.Fatal("names")
	}
	if uid, err := coreutils.LookupUID(env, "bob"); err != nil || uid != 1000 {
		t.Fatal("bob")
	}
	if _, err := coreutils.LookupGID(env, "nobody"); !errors.Is(err, coreutils.ErrNotFound) {
		t.Fatal("nobody")
	}
	if g := coreutils.ParseGroup("users:x:100:bob,eve\n"); len(g) != 1 || len(g[0].Members) != 2 {
		t.Fatalf("%v", g)
	}
}

func TestGetenvTakesTheLast(t *testing.T) {
	env := &coreutils.Env{Environ: []string{"A=1", "B=2", "A=3"}}
	if coreutils.Getenv(env, "A") != "3" || coreutils.Getenv(env, "C") != "" {
		t.Fatal("Getenv")
	}
}

func TestMetaOfAndCleanErr(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", strings.Repeat("x", 600), 0o644)
	fi, _ := b.FS.Stat("/f")
	if m := coreutils.MetaOf(fi); m.Blocks != 2 || m.Nlink != 1 {
		t.Fatalf("%+v", m)
	}
	pe := &fs.PathError{Op: "open", Path: "/x", Err: fs.ErrNotExist}
	if !errors.Is(coreutils.CleanErr(pe), fs.ErrNotExist) || strings.Contains(coreutils.CleanErr(pe).Error(), "/x") {
		t.Fatal("CleanErr")
	}
	le := &os.LinkError{Op: "link", Old: "/a", New: "/b", Err: fs.ErrExist}
	if got := coreutils.CleanErr(le).Error(); strings.Contains(got, "/a") {
		t.Fatalf("CleanErr of a link error: %q", got)
	}
}

func BenchmarkEachLine(b *testing.B) {
	text := strings.Repeat("a line of text\n", 100)
	for b.Loop() {
		_ = coreutils.EachLine(strings.NewReader(text), func(string, bool) error { return nil })
	}
}

func BenchmarkParsePasswd(b *testing.B) {
	data := strings.Repeat("bob:x:1000:100::/home/bob:/bin/sh\n", 20)
	for b.Loop() {
		coreutils.ParsePasswd(data)
	}
}

func BenchmarkParseGroup(b *testing.B) {
	data := strings.Repeat("users:x:100:bob,eve\n", 20)
	for b.Loop() {
		coreutils.ParseGroup(data)
	}
}

func BenchmarkGetenv(b *testing.B) {
	env := &coreutils.Env{Environ: []string{"A=1", "B=2", "PATH=/bin"}}
	for b.Loop() {
		coreutils.Getenv(env, "PATH")
	}
}

// bufferedOut counts flushes.
type bufferedOut struct {
	strings.Builder
	flushes int
}

func (b *bufferedOut) Flush() error {
	b.flushes++
	return nil
}

func TestFlush(t *testing.T) {
	out := &bufferedOut{}
	coreutils.Flush(&coreutils.Env{Stdout: out})
	coreutils.Flush(&coreutils.Env{Stdout: io.Discard})
	if out.flushes != 1 {
		t.Fatalf("%d flushes", out.flushes)
	}
}

func TestQuote(t *testing.T) {
	cases := map[string]string{
		"plain.txt": "plain.txt", "a b": "'a b'", "it's": `'it'\''s'`, "": "''",
		"a\nb": `'a'$'\n''b'`, "\x1b[2J": `$'\033''[2J'`, "x\xff": `'x'$'\377'`,
		"\a": `$'\a'`, "a\u0085": `'a'$'\302\205'`,
	}
	for in, want := range cases {
		if got := coreutils.Quote(in); got != want {
			t.Errorf("Quote(%q) = %s, want %s", in, got, want)
		}
	}
	if coreutils.QuoteAlways("plain") != "'plain'" {
		t.Error("QuoteAlways leaves a plain name bare")
	}
}

func TestPrintable(t *testing.T) {
	if coreutils.Printable("a name.txt") != "a name.txt" || coreutils.Printable("zażółć") != "zażółć" {
		t.Error("printable text changed")
	}
	for in, want := range map[string]string{"a\nb": `'a'$'\n''b'`, "x\xff": `'x'$'\377'`, "\x1b[2J": `$'\033''[2J'`} {
		if got := coreutils.Printable(in); got != want {
			t.Errorf("Printable(%q) = %s, want %s", in, got, want)
		}
	}
}

func TestErrText(t *testing.T) {
	pe := &fs.PathError{Op: "open", Path: "/x", Err: syscall.ENOENT}
	if got := coreutils.ErrText(pe); got != "No such file or directory" {
		t.Errorf("%q", got)
	}
	if got := coreutils.ErrText(errors.New("invalid input")); got != "invalid input" {
		t.Errorf("a non-errno changed: %q", got)
	}
	if got := coreutils.ErrText(&wrapped{syscall.ENOENT}); got != "x: no such file or directory" {
		t.Errorf("a message around an errno lost: %q", got)
	}
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdout: &out, Stderr: &errOut}
	coreutils.ReportFile(env, "cat", "a\nb", pe)
	if errOut.String() != "cat: 'a'$'\\n''b': No such file or directory\n" {
		t.Errorf("%q", errOut.String())
	}
}

func BenchmarkQuote(b *testing.B) {
	for b.Loop() {
		coreutils.Quote("a name\nwith a newline")
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		coreutils.Printable("/var/log/messages.1")
	}
}

func BenchmarkErrText(b *testing.B) {
	err := &fs.PathError{Op: "open", Path: "/x", Err: syscall.ENOENT}
	for b.Loop() {
		coreutils.ErrText(err)
	}
}

// wrapped is a message of its own around an errno, as fmt.Errorf("x: %w")
// makes one.
type wrapped struct{ err error }

// Error is "x: reason".
func (w *wrapped) Error() string { return "x: " + w.err.Error() }

// Unwrap is the errno.
func (w *wrapped) Unwrap() error { return w.err }
