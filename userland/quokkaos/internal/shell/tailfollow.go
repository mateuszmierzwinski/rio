package shell

import (
	"io"
	"os"
	"time"
)

// followInterval is how often tail -f looks for more: often enough to read
// as live, rarely enough to cost nothing on an idle board.
const followInterval = 500 * time.Millisecond

// tailFollower is tail -f after the first output: each file named (never
// standard input, which GNU tail does not follow either) is looked at by
// name every followInterval, and what was added since is printed. Following
// the name rather than an open descriptor picks up a log that was rotated.
type tailFollower struct {
	s       *Shell
	out     io.Writer
	names   []string // as the user typed them, for headers and messages
	paths   []string // absolute
	offsets []int64  // how much of each file has been printed
	headers bool
	last    int // the file whose header was printed last
}

// followFiles follows o's files until ^C (the status is then 130) or until
// the output can no longer be written (status 1).
func (s *Shell) followFiles(out io.Writer, o textOptions) int {
	f := newTailFollower(s, out, o)
	if len(f.paths) == 0 {
		return 0
	}
	tick := time.NewTicker(followInterval)
	defer tick.Stop()
	for {
		select {
		case <-s.ctx.Done():
			return s.killedStatus()
		case <-tick.C:
			if f.poll() != nil {
				return 1
			}
		}
	}
}

// newTailFollower starts each file at its present size: what tail already
// printed is not printed again.
func newTailFollower(s *Shell, out io.Writer, o textOptions) *tailFollower {
	f := &tailFollower{s: s, out: out, headers: o.headers}
	for _, name := range o.files {
		if name == "-" {
			continue
		}
		path, size := s.abs(name), int64(0)
		if fi, err := os.Stat(path); err == nil {
			size = fi.Size()
		}
		f.names, f.paths, f.offsets = append(f.names, name), append(f.paths, path), append(f.offsets, size)
	}
	f.last = len(f.paths) - 1
	return f
}

// poll prints what was added to every file since the last look.
func (f *tailFollower) poll() error {
	for i := range f.paths {
		if err := f.catchUp(i); err != nil {
			return err
		}
	}
	return nil
}

// catchUp prints what was added to file i. A file that shrank was
// truncated, and is printed again from its start, as GNU tail does; one
// that is missing (between a rotation's rename and create) is looked for
// again next time.
func (f *tailFollower) catchUp(i int) error {
	fi, err := os.Stat(f.paths[i])
	if err != nil {
		return nil
	}
	size := fi.Size()
	if size < f.offsets[i] {
		f.s.errorf(msgNamed, "tail", f.names[i]+": file truncated")
		f.offsets[i] = 0
	}
	if size == f.offsets[i] {
		return nil
	}
	if f.headers && f.last != i {
		writeTextHeader(f.out, f.names[i], false)
		f.last = i
	}
	n, err := f.copyRange(f.paths[i], f.offsets[i], size)
	f.offsets[i] += n
	return err
}

// copyRange prints bytes [from, to) of the file at path. Only a failed
// write is an error: a file that cannot be opened this time is tried again.
func (f *tailFollower) copyRange(path string, from, to int64) (int64, error) {
	file, err := os.Open(path) // #nosec G304 -- the user's own file, in their own shell
	if err != nil {
		return 0, nil
	}
	defer func() { _ = file.Close() }()
	return io.Copy(f.out, io.NewSectionReader(file, from, to-from))
}
