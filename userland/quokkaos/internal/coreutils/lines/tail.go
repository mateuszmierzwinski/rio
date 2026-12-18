package lines

import (
	"context"
	"fmt"
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const tailUsage = "tail [-fFqv] [--retry] [-n [+]N | -c [+]N] [file]..."

// tailTool writes the last lines (or bytes) of each input, or from a line
// (byte) on with +N; with -f it then follows the files as they grow.
type tailTool struct{}

// Run is tail.
func (tailTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "tail")
	o, files, err := parseTailArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	if len(files) == 0 {
		files = []string{coreutils.Stdin}
	}
	f := &follower{s: s, opts: o}
	status := f.printAll(files)
	if o.follow && hasNamedFile(files) {
		status = max(status, f.run())
	}
	return s.finish(status)
}

// parseTailArgs reads tail's options, the old "-N" form included. -F is
// --follow with --retry: a file that goes away is waited for.
func parseTailArgs(env *coreutils.Env, args []string) (tailOptions, []string, error) {
	fs := getopt.NewFlagSet("tail", tailUsage, env.Stderr)
	var cf countFlags
	var o tailOptions
	var byName bool
	cf.bind(fs)
	boolFlag(fs, &o.follow, "f", "follow", "output appended data as the file grows")
	boolFlag(fs, &byName, "F", "", "same as --follow --retry")
	fs.BoolVar(&o.retry, "retry", false, "keep trying to open a file that is missing")
	files, err := getopt.Parse(fs, rewriteObsoleteCount(args, "n"), "qvfF", "nc")
	if err != nil {
		return tailOptions{}, nil, err
	}
	c, err := cf.count()
	o.count, o.bytes, o.fromStart = c.n, cf.byteMode(), c.sign == '+'
	o.follow, o.retry = o.follow || byName, o.retry || byName
	o.headers = cf.headers(len(files))
	return o, files, err
}

// hasNamedFile is whether any operand is a file rather than standard
// input, which -f does not follow (a pipe has no end to wait at).
func hasNamedFile(files []string) bool {
	for _, f := range files {
		if f != coreutils.Stdin {
			return true
		}
	}
	return false
}

// copy writes what tail keeps of r.
func (o tailOptions) copy(w io.Writer, r io.Reader) error {
	switch {
	case o.fromStart && o.bytes:
		return copyFromByte(w, r, o.count)
	case o.fromStart:
		return copyFromLine(w, r, o.count)
	case o.bytes:
		return copyLastBytes(w, r, o.count)
	}
	return copyLastLines(w, r, o.count)
}

// printAll writes each input's tail and records the files to follow: those
// read, at the size read, and with --retry those that could not be.
func (f *follower) printAll(files []string) int {
	status := 0
	for _, file := range files {
		st := f.s.each([]string{file}, func(r io.Reader, _ string) error { return f.printFirst(r, file) })
		if st != 0 && f.opts.retry && file != coreutils.Stdin {
			f.files = append(f.files, followed{name: file, missing: true})
		}
		status = max(status, st)
	}
	return status
}

// printFirst writes one input's tail under its header and, for a file,
// records how much of it was read.
func (f *follower) printFirst(r io.Reader, file string) error {
	f.last = ""
	f.header(file)
	cr := &countingReader{r: r}
	err := f.opts.copy(f.s.out, cr)
	if file != coreutils.Stdin {
		f.files = append(f.files, followed{name: file, offset: cr.n})
	}
	return err
}

// header writes file's header when headers are on and the last output
// came from another file.
func (f *follower) header(file string) {
	if !f.opts.headers || f.last == file {
		return
	}
	_ = writeHeader(f.s.out, file, !f.headed)
	f.headed, f.last = true, file
}

// run polls the followed files once a second, printing what was appended,
// until the context ends. Output is flushed before every wait so a reader
// on a pipe sees each line as it comes.
func (f *follower) run() int {
	if len(f.files) == 0 {
		return f.s.report(ErrNoFilesLeft)
	}
	for {
		f.s.flush()
		if !f.s.env.Sys.Sleep(f.s.ctx, time.Second) {
			return 0
		}
		for i := range f.files {
			f.poll(&f.files[i])
		}
	}
}

// poll checks one file: gone, back, truncated or grown.
func (f *follower) poll(fl *followed) {
	info, err := f.s.env.FS.Stat(fl.name)
	if err != nil {
		f.lost(fl, err)
		return
	}
	if fl.missing {
		f.notice(fl, "has appeared;  following new file")
		fl.missing, fl.offset = false, 0
	}
	if info.Size() < fl.offset {
		f.s.reportFile(fl.name, ErrTruncated)
		fl.offset = 0
	}
	if info.Size() > fl.offset {
		f.printNew(fl)
	}
}

// lost reports, once, a followed file that can no longer be read.
func (f *follower) lost(fl *followed, err error) {
	if fl.missing {
		return
	}
	fl.missing = true
	f.notice(fl, "has become inaccessible: "+coreutils.ErrText(err))
}

// notice prints "tail: 'file' text" about a followed file.
func (f *follower) notice(fl *followed, text string) {
	_, _ = fmt.Fprintf(f.s.env.Stderr, "tail: %s %s\n", coreutils.QuoteAlways(fl.name), text)
}

// printNew writes what was appended to a file since the last poll.
func (f *follower) printNew(fl *followed) {
	r, err := f.s.env.FS.Open(fl.name)
	if err != nil {
		f.lost(fl, err)
		return
	}
	defer func() { _ = r.Close() }()
	if _, err := io.CopyN(io.Discard, r, fl.offset); err != nil {
		return
	}
	f.header(fl.name)
	n, _ := io.Copy(f.s.out, r)
	fl.offset += n
}
