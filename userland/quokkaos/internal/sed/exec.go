package sed

import (
	"bufio"
	"context"
	"io"
	"os"
	"regexp"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// stepsPerCheck is how many commands run between looks at ctx: a script
// such as `:a;ba` never reads input, so the loop itself must notice.
const stepsPerCheck = 1024

// maxSpace bounds the pattern and hold spaces together: G, H and s can double
// them on every command, which outruns a check every stepsPerCheck.
var maxSpace = 256 << 20 // a variable only so that a test can lower it

// cycleEnds say what ending a cycle with each action does.
var cycleEnds = map[action]cycleEnd{
	actEnd:     {autoprint: true, appends: true},
	actDelete:  {appends: true},
	actRestart: {appends: true, restart: true},
	actQuit:    {autoprint: true, appends: true, stop: true},
	actQuitNow: {stop: true},
	actFail:    {stop: true},
}

// machine runs a parsed program over its input: the pattern and hold
// spaces, the queued appends, the open w and R files and the current line.
// It is the executor, separate from the parser.
type machine struct {
	ctx      context.Context
	env      *coreutils.Env
	opts     *options
	prog     *program
	quiet    bool
	sep      byte
	in       *inputStream
	out      *output // where p and autoprint go: stdout, or -i's temporary file
	stdout   *output
	stderr   *output
	wfiles   map[string]*output
	rfiles   map[string]*bufio.Reader
	closers  []io.Closer // the R files
	ps, hs   string
	nl       bool
	file     string
	lineNo   int
	pc       int
	steps    int
	tflag    bool
	lastRE   *regexp.Regexp
	appends  []appendItem
	restart  bool
	stopped  bool
	exit     int
	badInput bool
	panicked bool // a file could not be opened, written or renamed
	err      error
}

// newMachine is a machine for prog writing to env's streams.
func newMachine(ctx context.Context, env *coreutils.Env, o *options, prog *program) *machine {
	sep := byte('\n')
	if o.nullData {
		sep = 0
	}
	m := &machine{ctx: ctx, env: env, opts: o, prog: prog, quiet: o.quiet || prog.quiet, sep: sep,
		wfiles: map[string]*output{}, rfiles: map[string]*bufio.Reader{}}
	m.stdout = newOutput(env.Stdout, nil, sep)
	m.stderr = newOutput(env.Stderr, nil, sep)
	m.out = m.stdout
	return m
}

// run processes the operands (standard input when there are none) and
// returns sed's exit status.
func (m *machine) run(files []string) int {
	if err := m.openWFiles(); err != nil {
		coreutils.Report(m.env, "sed", err)
		return exitPanic
	}
	if m.opts.inPlace {
		m.runInPlace(files)
	} else {
		m.runStreams(files)
	}
	return m.finish()
}

// runStreams runs the files as one stream, or one stream each with -s.
func (m *machine) runStreams(files []string) {
	if len(files) == 0 {
		files = []string{coreutils.Stdin}
	}
	if !m.opts.separate {
		m.runCycles(newInputStream(m.env, files, m.sep))
		return
	}
	for _, f := range files {
		if m.stopped {
			return
		}
		m.runCycles(newInputStream(m.env, []string{f}, m.sep))
	}
}

// runCycles runs the script once per line of in until it is exhausted or
// a command stops sed.
func (m *machine) runCycles(in *inputStream) {
	m.startStream(in)
	for !m.stopped {
		if err := m.ctx.Err(); err != nil {
			m.err = err
			break
		}
		if !m.restart && !m.readLine() {
			break
		}
		m.restart = false
		m.endCycle(m.runScript())
	}
	m.badInput = m.badInput || in.bad
	if in.fatal {
		m.panicked, m.stopped = true, true
	}
}

// startStream begins a stream: with -s and -i line numbers and ranges
// start again for each file, as GNU's do (without them there is one stream).
func (m *machine) startStream(in *inputStream) {
	m.in = in
	m.lineNo = 0
	m.resetRanges()
}

// readLine reads the next line into the pattern space; false at the end.
func (m *machine) readLine() bool {
	rec, ok := m.in.next()
	if !ok {
		return false
	}
	m.ps, m.nl, m.file = rec.text, rec.nl, rec.file
	m.lineNo++
	m.tflag = false
	return true
}

// runScript runs the commands over the pattern space and returns how the
// cycle ends.
func (m *machine) runScript() action {
	cmds := m.prog.cmds
	for m.pc = 0; m.pc < len(cmds); {
		if m.cancelled() {
			return actFail
		}
		c := cmds[m.pc]
		m.pc++
		matched := m.matches(c)
		if m.err != nil {
			return actFail
		}
		if !matched {
			m.skipBlock(c)
			continue
		}
		if act := executors[c.name].exec(m, c); act != actNext {
			return act
		}
	}
	return actEnd
}

// skipBlock jumps past a { whose address did not match.
func (m *machine) skipBlock(c *command) {
	if c.name == '{' {
		m.pc = c.jump + 1
	}
}

// cancelled counts a command and, every stepsPerCheck, looks at ctx; it
// also stops a script whose spaces outgrow maxSpace.
func (m *machine) cancelled() bool {
	m.steps++
	if len(m.ps)+len(m.hs) > maxSpace {
		m.err = ErrSpaceTooLarge
		return true
	}
	if m.steps%stepsPerCheck != 0 {
		return false
	}
	if err := m.ctx.Err(); err != nil {
		m.err = err
		return true
	}
	return false
}

// endCycle autoprints, writes the queued appends and stops as act says.
// With -u it flushes; a failed flush is a write error, which stops sed:
// the error stays in the output's buffer, and finish (or editFile) reports
// it with GNU's status 4.
func (m *machine) endCycle(act action) {
	e := cycleEnds[act]
	if e.autoprint && !m.quiet {
		m.out.writeLine(m.ps, m.nl)
	}
	if e.appends {
		m.flushAppends()
	}
	m.restart = e.restart
	m.stopped = m.stopped || e.stop
	if m.opts.unbuffered && m.out.flush() != nil {
		m.stopped = true
	}
}

// flushAppends writes what a, r and R queued, in order.
func (m *machine) flushAppends() {
	for _, a := range m.appends {
		if a.isFile {
			m.copyFile(a.file)
		} else {
			m.out.write(a.text)
		}
	}
	m.appends = m.appends[:0]
}

// copyFile writes r's file; one that cannot be read is silently skipped,
// as GNU's is.
func (m *machine) copyFile(name string) {
	if name == "/dev/stdin" {
		m.out.copyFrom(m.env.Stdin)
		return
	}
	f, err := m.env.FS.Open(name)
	if err != nil {
		return
	}
	defer func() { _ = f.Close() }()
	m.out.copyFrom(f)
}

// openWFiles opens (and truncates) every w file once, before any input:
// /dev/stdout and /dev/stderr are the streams themselves.
func (m *machine) openWFiles() error {
	special := map[string]*output{"/dev/stdout": m.stdout, "/dev/stderr": m.stderr}
	for _, name := range m.prog.wfiles {
		if _, ok := m.wfiles[name]; ok {
			continue
		}
		if o, ok := special[name]; ok {
			m.wfiles[name] = o
			continue
		}
		f, err := m.env.FS.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o666)
		if err != nil {
			return &fileError{op: "couldn't open file", name: name, err: coreutils.CleanErr(err)}
		}
		m.wfiles[name] = newOutput(f, f, m.sep)
	}
	return nil
}

// readerFor is R's reader for name, opened on first use; nil when it
// cannot be read.
func (m *machine) readerFor(name string) *bufio.Reader {
	if r, ok := m.rfiles[name]; ok {
		return r
	}
	var r *bufio.Reader
	if name == "/dev/stdin" {
		r = bufio.NewReader(m.env.Stdin)
	} else if f, err := m.env.FS.Open(name); err == nil {
		r = bufio.NewReader(f)
		m.closers = append(m.closers, f)
	}
	m.rfiles[name] = r
	return r
}

// finish flushes and closes every output and works out the exit status.
func (m *machine) finish() int {
	werr := m.closeOutputs()
	switch {
	case m.err != nil:
		coreutils.Report(m.env, "sed", m.err)
		return exitBadUsage
	case werr != nil:
		coreutils.Report(m.env, "sed", werr)
		return exitPanic
	case m.panicked:
		return exitPanic
	case m.exit != 0:
		return m.exit
	case m.badInput:
		return exitBadInput
	}
	return exitOK
}

// closeOutputs flushes standard output and closes the w files; the first
// error wins.
func (m *machine) closeOutputs() error {
	var first error
	for _, o := range m.wfiles {
		if err := o.close(); err != nil && first == nil {
			first = err
		}
	}
	for _, c := range m.closers {
		_ = c.Close()
	}
	if err := m.stdout.flush(); err != nil && first == nil {
		first = err
	}
	if err := m.stderr.flush(); err != nil && first == nil {
		first = err
	}
	return first
}
