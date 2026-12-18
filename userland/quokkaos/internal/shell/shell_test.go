package shell

import (
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// osShell is a shell on the real operating system at dir.
func osShell(dir string, environ []string, stdin string) *Shell {
	return New(Config{
		Dir: dir, Environ: environ, Stdin: strings.NewReader(stdin),
		Procs: shellos.Procs{}, FS: shellos.FS{}, Signals: shellos.Signals{},
	})
}

// run runs one line in a fresh shell at dir and returns stdout, stderr, status.
func run(t *testing.T, dir, line string) (string, string, int) {
	t.Helper()
	var out, errOut strings.Builder
	s := osShell(dir, []string{"HOME=" + dir, "NAME=world", "PATH=/nonexistent"}, "") // the built-ins, not the host's programs
	st := s.RunLine(line, &out, &errOut)
	return out.String(), errOut.String(), st
}

func TestQuotesVariablesAndOperators(t *testing.T) {
	out, _, st := run(t, t.TempDir(), `A="x y"; echo 'a $A' "b $A" c\ d $? # comment; ignored`)
	if st != 0 || out != "a $A b x y c d 0\n" {
		t.Fatalf("%q %d", out, st)
	}
	for _, bad := range []string{`echo "open`, "echo >", "; echo", "a && && b"} {
		if _, _, st := run(t, t.TempDir(), bad); st != 2 {
			t.Errorf("%q: status %d, want 2", bad, st)
		}
	}
}

func TestFileCommandsAndRedirection(t *testing.T) {
	dir := t.TempDir()
	if _, e, st := run(t, dir, "mkdir -p a/b && echo hi > a/b/f && echo more >> a/b/f && cp a/b/f g && mv g h"); st != 0 {
		t.Fatalf("status %d: %s", st, e)
	}
	if out, _, _ := run(t, dir, "cat h"); out != "hi\nmore\n" {
		t.Fatalf("cat: %q", out)
	}
	if out, _, _ := run(t, dir, "ls"); out != "a/\nh\n" {
		t.Fatalf("ls: %q", out)
	}
	if out, _, _ := run(t, dir, "head -n 1 h"); out != "hi\n" {
		t.Fatalf("head: %q", out)
	}
	if _, _, st := run(t, dir, "chmod 600 h"); st != 0 {
		t.Fatal("chmod")
	}
	if fi, _ := os.Stat(filepath.Join(dir, "h")); fi.Mode().Perm() != 0o600 {
		t.Fatalf("mode %v", fi.Mode())
	}
	if _, _, st := run(t, dir, "rm -r a && rm h"); st != 0 {
		t.Fatal("rm")
	}
	if entries, _ := os.ReadDir(dir); len(entries) != 0 {
		t.Fatalf("left %v", entries)
	}
}

func TestStatusAndAndAnd(t *testing.T) {
	dir := t.TempDir()
	if out, _, st := run(t, dir, "false && echo no; echo $?"); out != "1\n" || st != 0 {
		t.Fatalf("%q %d", out, st)
	}
	if _, errOut, st := run(t, dir, "nosuchcommand"); st != 127 || !strings.Contains(errOut, "not found") {
		t.Fatalf("%q %d", errOut, st)
	}
	if _, _, st := run(t, dir, "rm /"); st != 1 {
		t.Fatal("rm / must be refused")
	}
}

func TestWorkingDirectoryAndEnvironment(t *testing.T) {
	dir := t.TempDir()
	var out, errOut strings.Builder
	s := osShell(dir, []string{"HOME=" + dir}, "")
	s.RunLine("mkdir sub; cd sub; export X=1; pwd; echo $X; unset X; echo [$X]; cd; pwd", &out, &errOut)
	want := filepath.Join(dir, "sub") + "\n1\n[]\n" + dir + "\n"
	if out.String() != want || errOut.String() != "" {
		t.Fatalf("out %q err %q", out.String(), errOut.String())
	}
}

func TestLoopStopsAtExitAndRunsPrograms(t *testing.T) {
	var out, errOut strings.Builder
	s := osShell(t.TempDir(), os.Environ(), "")
	st := s.Loop(strings.NewReader("echo one\n/bin/sh -c 'exit 3'\necho $?\nexit 4\necho never\n"), &out, &errOut, false)
	if st != 4 || out.String() != "one\n3\n" {
		t.Fatalf("status %d out %q err %q", st, out.String(), errOut.String())
	}
}

func TestWriteReadsStandardInput(t *testing.T) {
	dir := t.TempDir()
	var out, errOut strings.Builder
	s := osShell(dir, nil, "line 1\nline 2\n")
	if st := s.RunLine("write f", &out, &errOut); st != 0 {
		t.Fatal(errOut.String())
	}
	if b, _ := os.ReadFile(filepath.Join(dir, "f")); string(b) != "line 1\nline 2\n" {
		t.Fatalf("%q", b)
	}
}

func BenchmarkParse(b *testing.B) {
	for b.Loop() {
		_, _ = syntax.Parse(`mkdir -p "/var/lib/$X" && echo 'done' >> /var/log/x; ls -l`, syntax.Config{})
	}
}

func TestKillArgs(t *testing.T) {
	sig, targets, err := killArgs([]string{"-9", "binnacle", "12"})
	if err != nil || sig != syscall.SIGKILL || len(targets) != 2 {
		t.Fatalf("-9 binnacle 12: %v %v %v", sig, targets, err)
	}
	if sig, _, err := killArgs([]string{"7"}); err != nil || sig != syscall.SIGTERM {
		t.Fatalf("default signal: %v %v", sig, err)
	}
	for _, bad := range [][]string{{}, {"-9"}, {"-x", "1"}, {"-99", "1"}, {"-s"}} {
		if _, _, err := killArgs(bad); err == nil {
			t.Errorf("killArgs(%q) accepted", bad)
		}
	}
}

func TestPidsOfAPlainNumber(t *testing.T) {
	if pids, err := pidsOf("42"); err != nil || len(pids) != 1 || pids[0] != 42 {
		t.Fatalf("pidsOf(42) = %v, %v", pids, err)
	}
}

func BenchmarkKillArgs(b *testing.B) {
	for b.Loop() {
		_, _, _ = killArgs([]string{"-15", "binnacle"})
	}
}
