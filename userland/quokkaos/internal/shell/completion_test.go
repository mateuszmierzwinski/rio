package shell

import (
	"os"
	"path/filepath"
	"reflect"
	"strings"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

func TestWordStartStopsAtBlanksAndOperators(t *testing.T) {
	cases := map[string]int{"echo hi": 5, "ls|gr": 3, "a;b": 2, "x": 0, "": 0, "cat <fi": 5}
	for line, want := range cases {
		r := []rune(line)
		if got := wordStart(r, len(r)); got != want {
			t.Errorf("wordStart(%q) = %d, want %d", line, got, want)
		}
	}
}

func TestCommandPosition(t *testing.T) {
	yes := []string{"", "  ", "ls | ", "a; ", "a && ", "if true; then ", "( ", "while x; do "}
	no := []string{"ls ", "echo a ", "cat file "}
	for _, b := range yes {
		if !commandPosition(b) {
			t.Errorf("%q should be a command position", b)
		}
	}
	for _, b := range no {
		if commandPosition(b) {
			t.Errorf("%q should not be a command position", b)
		}
	}
}

func TestWithPrefixSorts(t *testing.T) {
	got := withPrefix(map[string]bool{"uptime": true, "uname": true, "ls": true}, "u")
	if !reflect.DeepEqual(got, []string{"uname", "uptime"}) {
		t.Fatalf("%q", got)
	}
}

func TestSplitPathWord(t *testing.T) {
	cases := map[string][2]string{"src/go": {"src/", "go"}, "file": {"", "file"}, "/": {"/", ""}, "a/b/": {"a/b/", ""}}
	for in, want := range cases {
		if d, b := splitPathWord(in); d != want[0] || b != want[1] {
			t.Errorf("splitPathWord(%q) = %q %q", in, d, b)
		}
	}
}

// completionDir builds: bin/{tool,toolbox} (executable), and a home with
// src/, notes.txt, .hidden and a link to src.
func completionDir(t *testing.T) string {
	t.Helper()
	dir := t.TempDir()
	for _, p := range []string{"bin/tool", "bin/toolbox"} {
		write(t, filepath.Join(dir, p), "#!/bin/sh\n", 0o755)
	}
	write(t, filepath.Join(dir, "bin/toolong.txt"), "x", 0o644)
	write(t, filepath.Join(dir, "home/notes.txt"), "x", 0o644)
	write(t, filepath.Join(dir, "home/.hidden"), "x", 0o644)
	if err := os.MkdirAll(filepath.Join(dir, "home/src/go"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("src", filepath.Join(dir, "home/srclink")); err != nil {
		t.Fatal(err)
	}
	return dir
}

func write(t *testing.T, p, body string, mode os.FileMode) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, []byte(body), mode); err != nil {
		t.Fatal(err)
	}
}

func complete(s *Shell, line string) (int, []string) {
	r := []rune(line)
	return shellCompleter{s: s}.Complete(r, len(r))
}

func TestCompletionOfCommandsAndPaths(t *testing.T) {
	dir := completionDir(t)
	s := osShell(filepath.Join(dir, "home"), []string{"PATH=" + filepath.Join(dir, "bin"), "HOME=" + filepath.Join(dir, "home")}, "")
	if _, got := complete(s, "too"); !reflect.DeepEqual(got, []string{"tool", "toolbox"}) {
		t.Errorf("commands: %q (a non-executable file must not be offered)", got)
	}
	if _, got := complete(s, "upt"); !reflect.DeepEqual(got, []string{"uptime"}) {
		t.Errorf("builtins: %q", got)
	}
	start, got := complete(s, "cat sr")
	if start != 4 || !reflect.DeepEqual(got, []string{"src/", "srclink/"}) {
		t.Errorf("paths: %d %q", start, got)
	}
	if _, got := complete(s, "ls src/"); !reflect.DeepEqual(got, []string{"src/go/"}) {
		t.Errorf("inside a directory: %q", got)
	}
	if _, got := complete(s, "ls ~/no"); !reflect.DeepEqual(got, []string{"~/notes.txt"}) {
		t.Errorf("tilde: %q", got)
	}
}

func TestCompletionHidesDotFilesUnlessAsked(t *testing.T) {
	dir := completionDir(t)
	s := osShell(filepath.Join(dir, "home"), nil, "")
	for _, c := range func() []string { _, c := complete(s, "ls "); return c }() {
		if strings.HasPrefix(c, ".") {
			t.Errorf("offered %q", c)
		}
	}
	if _, got := complete(s, "ls .h"); !reflect.DeepEqual(got, []string{".hidden"}) {
		t.Errorf("dot files when asked: %q", got)
	}
	if _, got := complete(s, "ls nowhere/x"); got != nil {
		t.Errorf("missing directory: %q", got)
	}
}

// fakeTerminal records mode changes.
type fakeTerminal struct{ modes []string }

func (f *fakeTerminal) Raw() error     { f.modes = append(f.modes, "raw"); return nil }
func (f *fakeTerminal) Cooked() error  { f.modes = append(f.modes, "cooked"); return nil }
func (f *fakeTerminal) Restore() error { f.modes = append(f.modes, "restore"); return nil }
func (f *fakeTerminal) Columns() int   { return 80 }

// signalTap hands the shell's Notify channel to the test.
type signalTap struct {
	noSignals
	notified chan chan<- os.Signal
}

func (s signalTap) Notify(c chan<- os.Signal, _ ...os.Signal) { s.notified <- c }

// editShell is an interactive shell on a fake terminal reading typed.
func editShell(signals port.SignalSource) (*Shell, *fakeTerminal, *lockedBuilder, *lockedBuilder) {
	term := &fakeTerminal{}
	s := New(Config{
		Dir: "/", Stdin: strings.NewReader(""), Interactive: true, Procs: sandboxProcs{}, FS: sandboxFS{},
		Signals: signals, Terminal: term,
	})
	return s, term, &lockedBuilder{}, &lockedBuilder{}
}

func TestEditLoopRunsLinesAndRestoresTheTerminal(t *testing.T) {
	s, term, out, errOut := editShell(noSignals{})
	in := "PS1='$ '\recho one\recho two \\\rthree\rnosuch_cmd_x\x03echo after\r\x04"
	st := s.Loop(strings.NewReader(in), out, errOut, true)
	o := out.String()
	if st != 0 || !strings.Contains(o, "one\n") || !strings.Contains(o, "two three\n") || !strings.Contains(o, "after\n") {
		t.Fatalf("status %d out %q err %q", st, o, errOut.String())
	}
	if strings.Contains(errOut.String(), "nosuch_cmd_x") {
		t.Fatal("a line abandoned with ^C ran")
	}
	if term.modes[0] != "raw" || term.modes[len(term.modes)-1] != "restore" {
		t.Fatalf("modes %q", term.modes)
	}
}

func TestInterruptAbandonsTheRunningLineNotTheShell(t *testing.T) {
	tap := signalTap{notified: make(chan chan<- os.Signal, 1)}
	s, _, out, errOut := editShell(tap)
	r, w, _ := os.Pipe()
	defer func() { _ = r.Close() }()
	done := make(chan int, 1) // the loop's status, read once
	go func() { done <- s.Loop(r, out, errOut, true) }()
	intr := <-tap.notified
	_, _ = w.WriteString("sleep 30; echo not-reached\r")
	time.Sleep(100 * time.Millisecond)
	intr <- syscall.SIGINT
	time.Sleep(100 * time.Millisecond)
	_, _ = w.WriteString("echo status $?\r\x04")
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatal("^C did not stop the sleep")
	}
	_ = w.Close()
	if o := out.String(); strings.Contains(o, "\nnot-reached\n") || !strings.Contains(o, "\nstatus 130\n") {
		t.Fatalf("out %q err %q", o, errOut.String())
	}
}

func TestBackgroundJobsOutliveTheirLine(t *testing.T) {
	s, _, out, errOut := editShell(noSignals{})
	in := "sleep 0.2 && echo bg-done &\rwait\r\x04"
	s.Loop(strings.NewReader(in), out, errOut, true)
	if !strings.Contains(out.String(), "bg-done") {
		t.Fatalf("the background job was stopped when its line ended: %q %q", out.String(), errOut.String())
	}
}

func BenchmarkWordStart(b *testing.B) {
	line := []rune("cat /etc/passwd | grep roo")
	for b.Loop() {
		wordStart(line, len(line))
	}
}

func BenchmarkCommandPosition(b *testing.B) {
	for b.Loop() {
		commandPosition("if true; then ")
	}
}

func BenchmarkWithPrefix(b *testing.B) {
	names := map[string]bool{"uptime": true, "uname": true, "ls": true, "umask": true}
	for b.Loop() {
		withPrefix(names, "u")
	}
}

func BenchmarkSplitPathWord(b *testing.B) {
	for b.Loop() {
		splitPathWord("src/go/quokka")
	}
}
