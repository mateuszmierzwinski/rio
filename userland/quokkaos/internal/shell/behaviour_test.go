package shell

import (
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
)

// runIn runs a script in a shell built by mk and returns stdout, stderr and
// the final status.
func runIn(s *Shell, src string) (string, string, int) {
	var out, errOut lockedBuilder
	s.RunScript(src, &out, &errOut)
	return out.String(), errOut.String(), s.Finish()
}

// limitedShell is an OS-less shell with the given limits.
func limitedShell(l Limits) *Shell {
	return New(Config{
		Dir: "/", Stdin: strings.NewReader(""), Procs: sandboxProcs{}, FS: sandboxFS{}, Signals: noSignals{},
		Builtins: PosixBuiltins(), Limits: l,
	})
}

func TestInteractiveLoopReadsUntilCommandsAreComplete(t *testing.T) {
	s := New(Config{
		Dir: t.TempDir(), Stdin: strings.NewReader(""), Interactive: true, Name: "sh",
		Procs: sandboxProcs{}, FS: sandboxFS{}, Signals: noSignals{}, Builtins: PosixBuiltins(),
	})
	in := "PS1='$ '\nif true\nthen echo yes\nfi\necho a; fi\necho 'two\nlines'\nnosuch_q\ncat <<E\nbody\nE\nexit 3\necho never\n"
	var out, errOut lockedBuilder
	if st := s.Loop(strings.NewReader(in), &out, &errOut, true); st != 3 {
		t.Fatalf("status %d", st)
	}
	o := out.String()
	for _, want := range []string{"yes\n", "> ", "two\nlines\n", "$ "} {
		if !strings.Contains(o, want) {
			t.Errorf("output %q lacks %q", o, want)
		}
	}
	if strings.Contains(o, "never") {
		t.Error("ran past exit")
	}
	if e := errOut.String(); !strings.Contains(e, "sh: syntax error near unexpected token `fi'") || strings.Contains(e, "line") {
		t.Errorf("interactive errors are reported without line numbers: %q", e)
	}
}

func TestLoopEndsAtEndOfInputWithIncompleteCommand(t *testing.T) {
	s := limitedShell(Limits{})
	var out, errOut lockedBuilder
	if st := s.Loop(strings.NewReader("echo ok\nif true; then"), &out, &errOut, false); st != 2 || out.String() != "ok\n" {
		t.Fatalf("status %d out %q err %q", st, out.String(), errOut.String())
	}
}

func TestRecursionIsBounded(t *testing.T) {
	for _, src := range []string{"f() { f; }; f", "e='eval \"$e\"'; eval \"$e\"", "f() { echo $(f); }; f", "f() { (f); }; f"} {
		// Inside $( ) or ( ) the error ends only that subshell, so the
		// outer status may be 0; the error itself must be reported.
		out, errOut, st := runIn(limitedShell(Limits{MaxDepth: 30}), src)
		if !strings.Contains(errOut, errTooDeep.Error()) {
			t.Errorf("%q: status %d out %q err %q", src, st, out, errOut)
		}
	}
}

func TestExpansionsAreBounded(t *testing.T) {
	cases := []string{
		"x=aaaaaaaaaaaaaaaa; while :; do x=$x$x; done",
		"set -- a; while :; do set -- \"$@\" \"$@\"; done",
		"x=$(while :; do echo yyyyyyyyyyyyyyyy; done)",
	}
	for _, src := range cases {
		_, errOut, st := runIn(limitedShell(Limits{MaxValue: 1 << 12, MaxFields: 256, MaxSteps: 100000}), src)
		if st == 0 || !strings.Contains(errOut, errTooLarge.Error()) {
			t.Errorf("%q: status %d err %q", src, st, errOut)
		}
	}
}

func TestStepBudgetEndsInfiniteLoops(t *testing.T) {
	done := make(chan int, 1) // the status
	go func() {
		_, _, st := runIn(limitedShell(Limits{MaxSteps: 500}), "while :; do :; done & while :; do :; done")
		done <- st
	}()
	select {
	case st := <-done:
		if st != 125 {
			t.Fatalf("status %d", st)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the step budget did not stop the loops")
	}
}

// A program or a list started in ( … & ) goes on when the subshell is over;
// it once ended with it, often before the program had even started.
func TestBackgroundJobsOutliveTheirSubshell(t *testing.T) {
	for _, script := range []string{
		"(/bin/sh -c 'sleep 0.2; echo ran' > out &)",
		"({ sleep 0.2; echo ran > out; } &)",
		"((/bin/sh -c 'sleep 0.2; echo ran' > out &))",
	} {
		s := osShell(t.TempDir(), []string{"PATH=/usr/bin:/bin"}, "")
		out, errOut, st := runIn(s, script+"; until [ -s out ]; do n=x$n; [ ${#n} -lt 50 ] || exit 9; sleep 0.1; done; cat out")
		if out != "ran\n" || st != 0 {
			t.Errorf("%s: out %q err %q status %d", script, out, errOut, st)
		}
	}
}

// $(…) has one reader: what a job in it would write later is not waited for.
func TestBackgroundJobsEndWithTheirCommandSubstitution(t *testing.T) {
	out, errOut, st := runIn(osShell(t.TempDir(), []string{"PATH=/usr/bin:/bin"}, ""), "(x=$( { sleep 0.3; echo late; } & echo now); sleep 0.5; echo \"$x\")")
	if out != "now\n" || st != 0 {
		t.Fatalf("%q %q %d", out, errOut, st)
	}
}

func TestBackgroundJobKilledByPid(t *testing.T) {
	out, errOut, st := runIn(limitedShell(Limits{}), "while :; do :; done & p=$!; kill -TERM $p; wait $p; echo $?")
	if st != 0 || out != "143\n" {
		t.Fatalf("out %q err %q status %d", out, errOut, st)
	}
}

func TestTrappedSignalRunsAtNextCommand(t *testing.T) {
	s := limitedShell(Limits{})
	var out, errOut lockedBuilder
	s.RunScript("trap 'echo got-usr1' USR1; trap '' HUP", &out, &errOut)
	s.traps.pending <- syscall.SIGUSR1
	s.RunScript("echo next; trap", &out, &errOut)
	if want := "got-usr1\nnext\ntrap -- '' HUP\ntrap -- 'echo got-usr1' USR1\n"; out.String() != want {
		t.Fatalf("out %q err %q", out.String(), errOut.String())
	}
}

func TestScriptWithoutShebangRunsAsShellScript(t *testing.T) {
	dir := t.TempDir()
	script := filepath.Join(dir, "noshebang")
	if err := os.WriteFile(script, []byte("echo \"script $0 got $1\"; exit 4\n"), 0o700); err != nil { // #nosec G306 -- an executable fixture
		t.Fatal(err)
	}
	s := osShell(dir, []string{"PATH=/usr/bin:/bin"}, "")
	out, errOut, _ := runIn(s, "./noshebang arg; echo \"status $?\"")
	if out != "script ./noshebang got arg\nstatus 4\n" {
		t.Fatalf("out %q err %q", out, errOut)
	}
}

func TestSetOptionsAndPrompt(t *testing.T) {
	s := limitedShell(Limits{})
	s.SetOptions("exq")
	out, errOut, st := runIn(s, "echo $-; false; echo no")
	if out != "ex\n" || st != 1 || !strings.Contains(errOut, "+ echo ex") {
		t.Fatalf("out %q err %q status %d", out, errOut, st)
	}
	if p := limitedShell(Limits{}).Prompt(); !strings.HasPrefix(p, "/ ") {
		t.Fatalf("default prompt %q", p)
	}
}

func TestHelpTypeAndCommandDescribeBuiltins(t *testing.T) {
	out, _, st := runIn(osShell(t.TempDir(), []string{"PATH=/usr/bin:/bin"}, ""), "help | grep -c . >/dev/null && echo help-ok; f() { :; }; type f; PATH=/nonexistent; command -v cat; type ls")
	if st != 0 || out != "help-ok\nf is a function\ncat\nls is a shell builtin\n" {
		t.Fatalf("out %q status %d", out, st)
	}
}

func TestExternalProgramsAndCancellation(t *testing.T) {
	s := New(Config{
		Dir: t.TempDir(), Environ: []string{"PATH=/usr/bin:/bin"}, Stdin: strings.NewReader(""),
		Procs: shellos.Procs{}, FS: shellos.FS{}, Signals: noSignals{},
	})
	out, errOut, st := runIn(s, "/bin/sh -c 'sleep 5' & p=$!; kill $p; wait $p; echo $?; printf 'b\\na\\n' | sort | tr -d '\\n'")
	if st != 0 || out != "143\nab" {
		t.Fatalf("out %q err %q status %d", out, errOut, st)
	}
}

func BenchmarkRunScript(b *testing.B) {
	src := "i=0; while [ $i -lt 50 ]; do case $i in *5) x=${x:-}$i;; esac; i=$((i+1)); done; echo \"$x\""
	for b.Loop() {
		runIn(limitedShell(Limits{}), src)
	}
}
