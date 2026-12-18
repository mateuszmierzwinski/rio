package shell

import (
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
)

// boundedWriter keeps the first max bytes written and drops the rest, so a
// fuzzed script printing in a loop cannot exhaust memory.
type boundedWriter struct {
	mu  sync.Mutex // protects n
	n   int
	max int
}

func (b *boundedWriter) Write(p []byte) (int, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.n = min(b.n+len(p), b.max)
	return len(p), nil
}

// fuzzLimits are tight enough that any input finishes in milliseconds.
var fuzzLimits = Limits{MaxDepth: 40, MaxValue: 4096, MaxFields: 512, MaxSteps: 3000}

// sandboxShell is a shell that can reach nothing outside itself: no
// programs, no files, no signals, and only the language's built-ins.
func sandboxShell() *Shell {
	return New(Config{
		Dir: "/", Environ: []string{"PATH=/bin", "HOME=/home/q", "IFS= \t\n"}, Stdin: strings.NewReader("line one\nline two\n"),
		Name: "fuzz", Procs: sandboxProcs{}, FS: sandboxFS{}, Signals: noSignals{},
		Builtins: PosixBuiltins(), Limits: fuzzLimits,
	})
}

// FuzzShell runs arbitrary input as a script. Whatever it is, the shell must
// not panic, must not hang, and must not reach the operating system.
func FuzzShell(f *testing.F) {
	for _, seed := range fuzzSeeds(f) {
		f.Add(seed)
	}
	f.Fuzz(func(t *testing.T, src string) {
		s := sandboxShell()
		w := &boundedWriter{max: 1 << 16}
		s.RunScript(src, w, w)
		s.Finish()
		s.waitAllJobs()
	})
}

// fuzzSeeds are a few hand-picked scripts and every case of the
// differential corpus.
func fuzzSeeds(f *testing.F) []string {
	seeds := []string{
		"f() { f; }; f", "x=a; while :; do x=$x$x; done", "eval 'eval \"$0\"'", "echo $(echo $(echo $((1<<62))))",
		"set -- a b; for i; do shift; done; echo ${#}", "trap 'echo t' EXIT; exit 3", "read a b; echo \"$a|$b\"",
		"case x in (x|y) echo ${x:-${y:=z}};; esac", ": ${1?boom}", "printf '%*d%b' 99999 1 '\\0101\\c'",
		"yes() { while :; do echo y; done; }; yes | { read l; echo $l; }", "cat <<-E\n\t$((x+=1))\n\tE\n",
		"getopts ab: o -b; echo $o $OPTARG", "f() { local x=1; f2; }; f2() { echo $x; }; f &\nwait $!",
	}
	paths, err := filepath.Glob("testdata/diff/*.cases")
	if err != nil {
		f.Fatal(err)
	}
	for _, p := range paths {
		data, err := os.ReadFile(p) // #nosec G304 -- a test fixture
		if err != nil {
			f.Fatal(err)
		}
		seeds = append(seeds, strings.Split(string(data), "\n#### ")...)
	}
	return seeds
}

// waitAllJobs waits for the background jobs a fuzzed script left, so none
// outlives its iteration.
func (s *Shell) waitAllJobs() {
	for _, j := range s.jobs.all() {
		<-j.done
	}
}

func TestSandboxReachesNothing(t *testing.T) {
	s := sandboxShell()
	var out lockedBuilder
	s.RunScript("ls /; cat /etc/passwd; /bin/sh -c 'echo escaped'; echo x > /tmp/fuzzed; exec /bin/true; echo after", &out, &out)
	if strings.Contains(out.String(), "escaped") || strings.Contains(out.String(), "root:") {
		t.Fatalf("sandbox leaked: %q", out.String())
	}
	if _, err := os.Stat("/tmp/fuzzed"); err == nil {
		t.Fatal("the sandbox wrote a file")
	}
}
