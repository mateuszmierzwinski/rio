package shell

import (
	"errors"
	"io"
	"os"
	"strings"
	"sync"
	"syscall"
)

// readerEntry is a descriptor reading from r (an *os.File stays one).
func readerEntry(r io.Reader) *fdEntry {
	if r == nil {
		return nil
	}
	e := &fdEntry{r: r}
	e.file, _ = r.(*os.File)
	return e
}

// writerEntry is a descriptor writing to w (an *os.File stays one).
func writerEntry(w io.Writer) *fdEntry {
	if w == nil {
		return nil
	}
	e := &fdEntry{w: w}
	e.file, _ = w.(*os.File)
	return e
}

// fileEntry is a descriptor for an open file, readable and writable.
func fileEntry(f io.ReadWriter) *fdEntry {
	e := &fdEntry{r: f, w: f}
	e.file, _ = f.(*os.File)
	return e
}

// reader is descriptor fd as a reader; a closed one reads as empty.
func (t *fdTable) reader(fd int) io.Reader {
	if e := t[fd]; e != nil && e.r != nil {
		return e.r
	}
	return strings.NewReader("")
}

// writer is descriptor fd as a writer; writing to a closed one fails.
func (t *fdTable) writer(fd int) io.Writer {
	if e := t[fd]; e != nil && e.w != nil {
		return e.w
	}
	return badFdWriter{}
}

// procIn is descriptor 0 as a program's standard input: the OS file when
// there is one, otherwise the reader; nil (/dev/null) when closed.
func (t *fdTable) procIn() io.Reader {
	e := t[0]
	switch {
	case e == nil || e.r == nil:
		return nil
	case e.file != nil:
		return e.file
	}
	return e.r
}

// procOut is descriptor fd (1 or 2) as a program's output.
func (t *fdTable) procOut(fd int) io.Writer {
	e := t[fd]
	switch {
	case e == nil || e.w == nil:
		return nil
	case e.file != nil:
		return e.file
	}
	return e.w
}

// badFdWriter is a closed descriptor.
type badFdWriter struct{}

func (badFdWriter) Write([]byte) (int, error) { return 0, errBadFd }

// pipeWriter is the write end of a pipeline element's output. When the
// reader has gone (EPIPE) it cancels the element, which then ends as if
// killed by SIGPIPE, so `while :; do echo y; done | head -n 1` stops.
type pipeWriter struct {
	w      io.Writer
	broken func()
}

func (p *pipeWriter) Write(b []byte) (int, error) {
	n, err := p.w.Write(b)
	if errors.Is(err, syscall.EPIPE) {
		p.broken()
	}
	return n, err
}

// limitBuffer collects a command substitution's output up to max bytes;
// past that writes fail and overflow is set. A background job inside the
// substitution may write at the same time as the foreground.
type limitBuffer struct {
	mu       sync.Mutex // protects b and overflow
	b        strings.Builder
	max      int
	overflow bool
}

func (l *limitBuffer) Write(p []byte) (int, error) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.b.Len()+len(p) > l.max {
		l.overflow = true
		return 0, errTooLarge
	}
	return l.b.Write(p)
}

// String is what was collected.
func (l *limitBuffer) String() string {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.b.String()
}

// tooLarge reports whether output was refused.
func (l *limitBuffer) tooLarge() bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.overflow
}
