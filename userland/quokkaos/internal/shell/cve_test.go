package shell

import (
	"strings"
	"testing"
	"time"
)

// The shell's CVE regression cases (CLAUDE.md Rule 25): the classes that
// have hit other shells, checked from the attacker's side.

// CVE-2014-6271 and CVE-2014-7169 (Shellshock): bash imported function
// definitions from environment variables and ran what followed them. This
// shell imports environment variables as plain strings, always.
func TestCVEShellshockEnvironmentIsNeverCode(t *testing.T) {
	env := []string{
		"X=() { :; }; echo SHELLSHOCK",
		"BASH_FUNC_f%%=() { echo SHELLSHOCK; }",
		"Y=() { (a)=>\\",
		"f=() { echo SHELLSHOCK; }",
	}
	s := New(Config{
		Dir: "/", Environ: env, Stdin: strings.NewReader(""), Procs: sandboxProcs{}, FS: sandboxFS{},
		Signals: noSignals{}, Builtins: PosixBuiltins(),
	})
	out, errOut, _ := runIn(s, "f 2>/dev/null; echo \"[$X]\"")
	if strings.Contains(out+errOut, "SHELLSHOCK\n") || !strings.Contains(out, "[() { :; }; echo SHELLSHOCK]") {
		t.Fatalf("environment interpreted: out %q err %q", out, errOut)
	}
}

// CVE-2014-7186/7187 (bash redir_stack and nested-loop overflows) and the
// generic "deeply nested input" class: nesting is bounded, not crashed on.
func TestCVEDeepNestingIsRefusedNotCrashed(t *testing.T) {
	inputs := []string{
		strings.Repeat("cat <<E\n", 200) + "E\n",
		strings.Repeat("for x in 1; do ", 5000) + strings.Repeat("done; ", 5000),
		strings.Repeat("$(", 5000) + strings.Repeat(")", 5000),
		strings.Repeat("${x:-", 5000) + strings.Repeat("}", 5000),
		"echo $((" + strings.Repeat("(", 100000) + "1" + strings.Repeat(")", 100000) + "))",
	}
	for _, src := range inputs {
		done := make(chan struct{})
		go func() {
			defer close(done)
			runIn(limitedShell(Limits{MaxDepth: 100}), src)
		}()
		select {
		case <-done:
		case <-time.After(20 * time.Second):
			t.Fatalf("input of %d bytes did not finish", len(src))
		}
	}
}

// Resource exhaustion through expansion: doubling a variable, multiplying
// fields, a wide printf, an exponential-looking pattern.
func TestCVEExpansionBombsAreBounded(t *testing.T) {
	cases := []string{
		"x=x; while :; do x=$x$x$x$x; done",
		"printf '%999999999d' 1 | { read l; echo ${#l}; }",
		"x=$(printf '%65536s'); y=$x$x$x$x$x$x$x$x$x$x$x$x$x$x$x$x$x$x",
		"case aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa in *a*a*a*a*a*a*a*a*a*a*b) echo m;; esac",
	}
	for _, src := range cases {
		start := time.Now()
		runIn(limitedShell(Limits{MaxValue: 1 << 16, MaxSteps: 100000}), src)
		if time.Since(start) > 10*time.Second {
			t.Errorf("%q took %v", src, time.Since(start))
		}
	}
}

// Command injection through data: values that look like code stay data
// unless the script itself says eval.
func TestCVEDataIsNotReinterpreted(t *testing.T) {
	src := `v='$(echo INJECTED); echo INJECTED2 ` + "`echo INJECTED3`" + `'
echo "$v"
echo $v
case $v in *) : ;; esac
set -- "$v"; echo "$1"
read r <<EOF
$v
EOF
echo "$r"`
	out, _, _ := runIn(limitedShell(Limits{}), src)
	if strings.Contains(out, "INJECTED\n") || strings.Contains(out, "INJECTED3\n") {
		t.Fatalf("data executed: %q", out)
	}
}

// Path traversal and odd names in a here-document or redirection target are
// the script's own business, but a NUL or an over-long name must not crash.
func TestCVEHostileRedirectionTargets(t *testing.T) {
	src := "echo x > \"$(printf 'a\\0b')\"; echo y > \"$(printf '%5000s' x)\"; echo done"
	out, _, _ := runIn(limitedShell(Limits{}), src)
	if out != "done\n" {
		t.Fatalf("out %q", out)
	}
}
