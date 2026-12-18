package pager

import (
	"regexp"
	"strconv"
	"strings"
	"sync"
	"testing"
)

// fakeTerm is a Terminal whose keys are a script and whose screen is
// recorded. Its keys end with the script, which ends the pager.
type fakeTerm struct {
	keys       *strings.Reader
	mu         sync.Mutex // protects out
	out        strings.Builder
	rows, cols int
}

func newFakeTerm(keys string, rows, cols int) *fakeTerm {
	return &fakeTerm{keys: strings.NewReader(keys), rows: rows, cols: cols}
}

func (f *fakeTerm) Read(p []byte) (int, error) { return f.keys.Read(p) }

func (f *fakeTerm) Write(p []byte) (int, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	return f.out.Write(p)
}

func (f *fakeTerm) Size() (int, int) { return f.rows, f.cols }

func (f *fakeTerm) output() string {
	f.mu.Lock()
	defer f.mu.Unlock()
	return f.out.String()
}

// ansi matches the escape sequences the pager draws with.
var ansi = regexp.MustCompile(`\x1b\[[0-9;?]*[A-Za-z]`)

// lastFrame is the rows of less's last full draw, escape sequences
// removed.
func (f *fakeTerm) lastFrame() []string {
	frames := strings.Split(f.output(), cursorHome)
	last := frames[len(frames)-1]
	return strings.Split(ansi.ReplaceAllString(last, ""), newline)
}

// numbered is "l1\nl2\n…ln\n".
func numbered(n int) string {
	var b strings.Builder
	for i := 1; i <= n; i++ {
		b.WriteString("l" + strconv.Itoa(i) + "\n")
	}
	return b.String()
}

// runLess pages docs with keys on a rows x cols screen and returns the
// terminal once the keys run out.
func runLess(t *testing.T, keys string, rows, cols int, o Options, docs ...Document) *fakeTerm {
	t.Helper()
	term := newFakeTerm(keys, rows, cols)
	if err := NewLess(term, docs, o).Run(); err != nil {
		t.Fatal(err)
	}
	return term
}
