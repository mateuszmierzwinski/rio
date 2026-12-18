package pager

import (
	"bufio"
	"io"
	"strings"
	"sync"
)

// streamDocument is a Document read from an io.Reader in the background, so
// the first screen shows before a long pipe has ended.
type streamDocument struct {
	name    string
	mu      sync.Mutex // protects lines and done
	lines   []string
	done    bool
	changed chan struct{} // capacity 1: a pending signal stands for any number of changes
}

// NewDocument starts reading r into a Document called name. The reading
// goroutine ends at the end of r or at a read error, both of which mark
// the document done; nothing waits for it, because the pager may exit (the
// user pressed q) while a pipe still has more to give.
func NewDocument(name string, r io.Reader) Document {
	d := &streamDocument{name: name, changed: make(chan struct{}, 1)}
	go d.load(bufio.NewReaderSize(r, maxLineBytes))
	return d
}

// NewTextDocument is a Document holding text, complete from the start: the
// help screens.
func NewTextDocument(name, text string) Document {
	d := &streamDocument{name: name, changed: make(chan struct{}, 1), done: true}
	d.lines = strings.Split(strings.TrimSuffix(text, "\n"), "\n")
	return d
}

// load reads lines until the input ends.
func (d *streamDocument) load(r *bufio.Reader) {
	for {
		line, n, err := readLine(r)
		if n > 0 {
			d.add(line)
		}
		if err != nil {
			d.finish()
			return
		}
	}
}

func (d *streamDocument) add(line string) {
	d.mu.Lock()
	d.lines = append(d.lines, line)
	d.mu.Unlock()
	d.signal()
}

func (d *streamDocument) finish() {
	d.mu.Lock()
	d.done = true
	d.mu.Unlock()
	d.signal()
}

// signal leaves one pending change for the pager, unless one is waiting.
func (d *streamDocument) signal() {
	select {
	case d.changed <- struct{}{}:
	default:
	}
}

func (d *streamDocument) Name() string { return d.name }

func (d *streamDocument) Lines() int {
	d.mu.Lock()
	defer d.mu.Unlock()
	return len(d.lines)
}

// Line is line i, or "" past the lines read.
func (d *streamDocument) Line(i int) string {
	d.mu.Lock()
	defer d.mu.Unlock()
	if i < 0 || i >= len(d.lines) {
		return ""
	}
	return d.lines[i]
}

func (d *streamDocument) Done() bool {
	d.mu.Lock()
	defer d.mu.Unlock()
	return d.done
}

func (d *streamDocument) Changed() <-chan struct{} { return d.changed }
