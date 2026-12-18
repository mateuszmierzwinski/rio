package shell

import (
	"bufio"
	"errors"
	"io"
	"os"
)

type headCmd struct{}

func (headCmd) Help() string {
	return "head [-n N|-c N] [-q|-v] [file…]  the first N lines (10), or bytes, of each file"
}
func (headCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	o, err := parseTextArgs(args[1:], false)
	if err != nil {
		return s.fail(errOut, "head", err)
	}
	return s.eachTextInput("head", o, out, func(in io.Reader, w io.Writer) error { return headOf(w, in, o) })
}

type tailCmd struct{}

func (tailCmd) Help() string {
	return "tail [-n [+]N|-c [+]N] [-f] [-q|-v] [file…]  the last N lines (10), or from line +N; -f follows"
}
func (tailCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	o, err := parseTextArgs(args[1:], true)
	if err != nil {
		return s.fail(errOut, "tail", err)
	}
	status := s.eachTextInput("tail", o, out, func(in io.Reader, w io.Writer) error { return tailOf(w, in, o) })
	if !o.follow {
		return status
	}
	return s.followFiles(out, o)
}

type clearCmd struct{}

func (clearCmd) Help() string { return "clear               clear the screen and its scrollback" }
func (clearCmd) Run(_ *Shell, _ []string, out, _ io.Writer) int {
	writeClearScreen(out)
	return 0
}

// eachTextInput runs each over every file head or tail was given (standard
// input when there are none, and for `-`), after the file's header when
// o.headers. A file that cannot be read is reported and the rest still
// run; the status is then 1. Output that cannot be written (a closed pipe)
// is reported as that, not as the file's fault, and stops the command.
func (s *Shell) eachTextInput(name string, o textOptions, out io.Writer, each func(io.Reader, io.Writer) error) int {
	files := o.files
	if len(files) == 0 {
		files = []string{"-"}
	}
	w := &trackedWriter{w: out}
	status, first := 0, true
	for _, path := range files {
		err := s.withTextInput(path, func(in io.Reader) error {
			if o.headers {
				writeTextHeader(w, path, first)
				first = false
			}
			return each(in, w)
		})
		if w.err != nil {
			s.errorf(msgNamed, name, "write error: "+errText(w.err))
			return 1
		}
		if err != nil {
			s.errorf(msgNamed, name, path+": "+errText(err))
			status = 1
		}
	}
	return status
}

// trackedWriter remembers the first write that failed, so a write error is
// told apart from a read error after the fact.
type trackedWriter struct {
	w   io.Writer
	err error
}

func (t *trackedWriter) Write(p []byte) (int, error) {
	n, err := t.w.Write(p)
	if err != nil && t.err == nil {
		t.err = err
	}
	return n, err
}

// withTextInput runs each on the file at path, or on standard input for
// `-`, closing the file afterwards.
func (s *Shell) withTextInput(path string, each func(io.Reader) error) error {
	if path == "-" {
		return each(s.stdin())
	}
	f, err := os.Open(s.abs(path)) // #nosec G304 -- the user's own file, in their own shell
	if err != nil {
		return err
	}
	defer func() { _ = f.Close() }()
	return each(f)
}

// headOf copies the first o.count lines, or bytes, of in.
func headOf(out io.Writer, in io.Reader, o textOptions) error {
	if o.bytes {
		_, err := io.CopyN(out, in, o.count)
		return ignoreEOF(err)
	}
	return copyLines(out, bufio.NewReader(in), o.count)
}

// tailOf copies the end of in that o asks for: from line or byte o.count
// on, or the last o.count of them. A regular file is read from its end; a
// pipe is read through, keeping only what will be printed.
func tailOf(out io.Writer, in io.Reader, o textOptions) error {
	if o.fromStart {
		return copyFromCount(out, in, o)
	}
	if f, ok := in.(regularFile); ok {
		if size, ok := readableFromEnd(f); ok {
			return tailOfFile(out, f, size, o)
		}
	}
	return tailOfStream(out, in, o)
}

// readableFromEnd is f's size when it can be read from its end: a regular
// file that answers positioned reads. A file under /proc is regular but has
// no positions (ESPIPE, or a size of 0 on Linux), so it is read through.
func readableFromEnd(f regularFile) (int64, bool) {
	fi, err := f.Stat()
	if err != nil || !fi.Mode().IsRegular() || fi.Size() == 0 {
		return 0, false
	}
	if _, err := f.ReadAt(make([]byte, 1), 0); err != nil && !errors.Is(err, io.EOF) {
		return 0, false
	}
	return fi.Size(), true
}

// copyFromCount is tail +N: everything from line (or byte) N on, the first
// being 1, as +0 is too.
func copyFromCount(out io.Writer, in io.Reader, o textOptions) error {
	r := bufio.NewReader(in)
	skip := max(o.count-1, 0)
	var err error
	if o.bytes {
		_, err = io.CopyN(io.Discard, r, skip)
		err = ignoreEOF(err)
	} else {
		err = skipLines(r, skip)
	}
	if err != nil {
		return err
	}
	_, err = io.Copy(out, r)
	return err
}

// tailOfFile copies the last o.count lines or bytes of a file of size
// bytes, without reading what comes before them.
func tailOfFile(out io.Writer, f regularFile, size int64, o textOptions) error {
	start := max(size-o.count, 0)
	if !o.bytes {
		var err error
		if start, err = lastLinesOffset(f, size, o.count); err != nil {
			return err
		}
	}
	_, err := io.Copy(out, io.NewSectionReader(f, start, size-start))
	return err
}

// tailOfStream copies the last o.count lines or bytes of a stream that has
// to be read to its end to find them.
func tailOfStream(out io.Writer, in io.Reader, o textOptions) error {
	if o.bytes {
		kept, err := lastBytes(in, o.count)
		if werr := writeSome(out, kept); werr != nil {
			return werr
		}
		return err
	}
	lines, err := lastLines(bufio.NewReader(in), o.count)
	for _, line := range lines {
		if werr := writeSome(out, line); werr != nil {
			return werr
		}
	}
	return err
}
