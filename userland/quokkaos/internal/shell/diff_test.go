package shell

import (
	"bufio"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
)

// corpusCase is one case of a testdata/diff/*.cases file.
type corpusCase struct {
	name          string
	body          string
	stderrDiffers bool // "#@ stderr-differs: why" — only whether stderr is empty is compared
}

// corpusGolden is what bash --posix did with a case.
type corpusGolden struct {
	status         int
	stdout, stderr string
}

// corpusEnviron is the environment gen_shell_goldens.sh gives bash.
var corpusEnviron = []string{"LC_ALL=C", "PATH=/usr/bin:/bin", "HOME=/home/quokka"}

// TestDifferentialCorpus runs every corpus case through this shell and
// compares output and status with what bash --posix produced
// (gen_shell_goldens.sh writes the goldens; this test never runs bash).
func TestDifferentialCorpus(t *testing.T) {
	topics, err := filepath.Glob("testdata/diff/*.cases")
	if err != nil || len(topics) == 0 {
		t.Fatalf("no corpus: %v", err)
	}
	total := 0
	for _, path := range topics {
		cases := readCases(t, path)
		goldens := readGoldens(t, strings.TrimSuffix(path, ".cases")+".golden")
		total += len(cases)
		t.Run(strings.TrimSuffix(filepath.Base(path), ".cases"), func(t *testing.T) {
			for _, c := range cases {
				t.Run(c.name, func(t *testing.T) {
					t.Parallel()
					checkCase(t, c, goldens)
				})
			}
		})
	}
	t.Logf("%d corpus cases in %d topics", total, len(topics))
}

// checkCase runs one case and compares it with its golden.
func checkCase(t *testing.T, c corpusCase, goldens map[string]corpusGolden) {
	want, ok := goldens[c.name]
	if !ok {
		t.Fatalf("no golden for %q: run gen_shell_goldens.sh", c.name)
	}
	got := runCorpusCase(t, c.body)
	if got.status != want.status {
		t.Errorf("status %d, bash %d", got.status, want.status)
	}
	if got.stdout != want.stdout {
		t.Errorf("stdout\n got: %q\nbash: %q", got.stdout, want.stdout)
	}
	if c.stderrDiffers && (got.stderr == "") != (want.stderr == "") || !c.stderrDiffers && got.stderr != want.stderr {
		t.Errorf("stderr\n got: %q\nbash: %q", got.stderr, want.stderr)
	}
}

// runCorpusCase runs a script as gen_shell_goldens.sh runs it under bash:
// a fresh directory, the fixed environment, $0 case.sh, empty input.
func runCorpusCase(t *testing.T, body string) corpusGolden {
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "case.sh"), []byte(body), 0o600); err != nil {
		t.Fatal(err)
	}
	s := New(Config{
		Dir: dir, Environ: corpusEnviron, Stdin: strings.NewReader(""), Name: "case.sh",
		Procs: shellos.Procs{}, FS: shellos.FS{}, Signals: noSignals{},
		Limits: Limits{MaxSteps: 5_000_000},
	})
	var out, errOut lockedBuilder
	done := make(chan int, 1) // the status; buffered so a late finish does not block
	go func() {
		s.RunScript(body, &out, &errOut)
		done <- s.Finish()
	}()
	select {
	case st := <-done:
		return corpusGolden{status: st, stdout: out.String(), stderr: errOut.String()}
	case <-time.After(20 * time.Second):
		t.Fatalf("timed out; stdout so far %q", out.String())
	}
	return corpusGolden{}
}

// readCases splits a .cases file at its "#### name" lines.
func readCases(t *testing.T, path string) []corpusCase {
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	var cases []corpusCase
	seen := map[string]bool{}
	for _, line := range strings.SplitAfter(string(data), "\n") {
		if name, ok := strings.CutPrefix(line, "#### "); ok {
			name = strings.TrimSuffix(name, "\n")
			if seen[name] {
				t.Fatalf("%s: case %q twice", path, name)
			}
			seen[name] = true
			cases = append(cases, corpusCase{name: name})
			continue
		}
		if len(cases) > 0 {
			c := &cases[len(cases)-1]
			c.body += line
			c.stderrDiffers = c.stderrDiffers || strings.HasPrefix(line, "#@ stderr-differs")
		}
	}
	return cases
}

// readGoldens reads a .golden file.
func readGoldens(t *testing.T, path string) map[string]corpusGolden {
	f, err := os.Open(path) // #nosec G304 -- a test fixture
	if err != nil {
		t.Fatalf("%v: run gen_shell_goldens.sh", err)
	}
	defer func() { _ = f.Close() }()
	r := bufio.NewReader(f)
	out := map[string]corpusGolden{}
	for {
		name, g, err := readGolden(r)
		if err == io.EOF {
			return out
		}
		if err != nil {
			t.Fatalf("%s: %v", path, err)
		}
		out[name] = g
	}
}

// readGolden reads one golden record.
func readGolden(r *bufio.Reader) (string, corpusGolden, error) {
	var g corpusGolden
	header, err := r.ReadString('\n')
	if err != nil {
		return "", g, err
	}
	name, ok := strings.CutPrefix(strings.TrimSuffix(header, "\n"), "#### ")
	if !ok {
		return "", g, fmt.Errorf("bad header %q", header)
	}
	status, err := readField(r, "status")
	if err != nil {
		return "", g, err
	}
	g.status, _ = strconv.Atoi(status)
	if g.stdout, err = readBlob(r, "stdout"); err != nil {
		return "", g, err
	}
	g.stderr, err = readBlob(r, "stderr")
	return name, g, err
}

// readField reads "key value\n".
func readField(r *bufio.Reader, key string) (string, error) {
	line, err := r.ReadString('\n')
	v, ok := strings.CutPrefix(strings.TrimSuffix(line, "\n"), key+" ")
	if err != nil || !ok {
		return "", fmt.Errorf("want %s, got %q (%v)", key, line, err)
	}
	return v, nil
}

// readBlob reads "key n\n", n bytes and a newline.
func readBlob(r *bufio.Reader, key string) (string, error) {
	n, err := readField(r, key)
	if err != nil {
		return "", err
	}
	size, err := strconv.Atoi(n)
	if err != nil {
		return "", err
	}
	buf := make([]byte, size+1)
	if _, err := io.ReadFull(r, buf); err != nil {
		return "", err
	}
	return string(buf[:size]), nil
}
