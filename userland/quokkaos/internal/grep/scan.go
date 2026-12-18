package grep

import (
	"bufio"
	"bytes"
	"errors"
	"io"
)

// The read buffer, and how much of a file's start is looked at for a NUL
// to call it binary (GNU's first buffer).
const (
	readBufSize = 64 << 10
	binaryProbe = 32 << 10
)

// searchReader searches one input, named name in output. A file found
// binary at its start is skipped whole under --binary-files=without-match.
func (s *session) searchReader(r io.Reader, name string) {
	br := bufio.NewReaderSize(r, readBufSize)
	f := &fileScan{s: s, name: name, binary: s.binaryAtStart(br)}
	if f.binary && s.o.binary == binaryWithoutMatch {
		f.finish()
		return
	}
	if err := f.scanLines(br); err != nil {
		s.fileError(name, err)
		return
	}
	f.finish()
}

// detectsBinary is whether a NUL makes input binary: not under -a and not
// under -z, where NUL is the line terminator.
func (s *session) detectsBinary() bool {
	return s.o.binary != binaryText && !s.o.nullData
}

// binaryAtStart is whether the input's first binaryProbe bytes hold a NUL.
func (s *session) binaryAtStart(br *bufio.Reader) bool {
	if !s.detectsBinary() {
		return false
	}
	head, _ := br.Peek(binaryProbe)
	return bytes.IndexByte(head, 0) >= 0
}

// lineOutput is whether selected lines themselves are printed (not -q,
// -l, -L or -c), which is when context and binary-file notices apply.
func (s *session) lineOutput() bool {
	o := s.o
	return !o.quiet && !o.listMatch && !o.listNoMatch && !o.count
}

// contextual is whether -A, -B or -C asked for context lines.
func (s *session) contextual() bool { return s.o.after > 0 || s.o.before > 0 }

// noteSelected records a selected line for the exit status (under -L it
// is a listed file that counts) and ends the whole run under -q.
func (s *session) noteSelected() {
	if !s.o.listNoMatch {
		s.selected = true
	}
	if s.o.quiet {
		s.done = true
	}
}

// scanLines reads the input a line at a time, only the current line in
// memory, until it ends, the file is done with, or the run is.
func (f *fileScan) scanLines(br *bufio.Reader) error {
	for !f.stop && !f.s.done {
		line, ok, err := readLine(br, f.s.eol, &f.buf)
		if ok {
			f.handle(line)
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		if err := f.s.ctx.Err(); err != nil {
			f.s.done = true
			return err
		}
	}
	return nil
}

// handle is one line: selected or not, or trailing context after -m ran
// out. A NUL in it makes the file binary from here on.
func (f *fileScan) handle(line []byte) {
	f.lineno++
	defer func() { f.offset += int64(len(line)) + 1 }()
	if f.noteBinary(line) && f.s.o.binary == binaryWithoutMatch {
		f.stop = true
		return
	}
	switch {
	case f.maxed:
		f.trailing(line)
	case f.s.m.matches(line) != f.s.o.invert:
		f.selected(line)
	default:
		f.rejected(line)
	}
}

// noteBinary marks the file binary when line holds a NUL; it reports
// whether the file is binary.
func (f *fileScan) noteBinary(line []byte) bool {
	if !f.binary && f.s.detectsBinary() && bytes.IndexByte(line, 0) >= 0 {
		f.binary = true
	}
	return f.binary
}

// selected is a selected line: counted, then printed as the output mode
// says. A binary file gets GNU's one-line notice instead, and is done.
func (f *fileScan) selected(line []byte) {
	f.count++
	f.s.noteSelected()
	o := f.s.o
	switch {
	case f.s.done:
		return
	case o.listMatch || o.listNoMatch:
		f.stop = true
		return
	case o.count:
	case f.binary && o.binary == binaryBinary:
		f.s.writeBinaryMatch(f.name)
		f.stop = true
		return
	default:
		f.printSelected(line)
	}
	f.checkMax()
}

// checkMax stops the file once -m's count is reached, after its trailing
// context when there is any to print.
func (f *fileScan) checkMax() {
	if f.s.o.maxCount < 0 || f.count < int64(f.s.o.maxCount) {
		return
	}
	if f.s.lineOutput() && f.afterLeft > 0 {
		f.maxed = true
		return
	}
	f.stop = true
}

// trailing is a line after -m's last match: context while any is due.
func (f *fileScan) trailing(line []byte) {
	f.afterLeft--
	f.printLine(line, f.lineno, f.offset, '-')
	if f.afterLeft <= 0 {
		f.stop = true
	}
}

// rejected is a line not selected: trailing context of the last selected
// line, or kept for the leading context of the next.
func (f *fileScan) rejected(line []byte) {
	if !f.s.lineOutput() {
		return
	}
	if f.afterLeft > 0 {
		f.afterLeft--
		f.printLine(line, f.lineno, f.offset, '-')
		return
	}
	f.remember(line)
}

// remember keeps a copy of line for -B, dropping the oldest past -B's count.
func (f *fileScan) remember(line []byte) {
	if f.s.o.before <= 0 {
		return
	}
	f.before = append(f.before, ctxLine{text: bytes.Clone(line), lineno: f.lineno, offset: f.offset})
	if len(f.before) > f.s.o.before {
		f.before = f.before[1:]
	}
}

// printSelected prints a selected line (its matches alone under -o) after
// the leading context kept for it, and starts its trailing context.
func (f *fileScan) printSelected(line []byte) {
	for _, c := range f.before {
		f.printLine(c.text, c.lineno, c.offset, '-')
	}
	f.before = f.before[:0]
	if f.s.o.only {
		f.printMatches(line)
	} else {
		f.printLine(line, f.lineno, f.offset, ':')
	}
	f.afterLeft = f.s.o.after
}

// printMatches prints each non-empty match of line on its own (-o), its
// -b offset the match's own.
func (f *fileScan) printMatches(line []byte) {
	for _, sp := range f.s.m.spans(line) {
		f.s.writeRecord(f.name, f.lineno, f.offset+int64(sp[0]), ':', line[sp[0]:sp[1]])
	}
}

// printLine prints one whole line, ':' marking a selected one and '-'
// context, with "--" first when it does not follow the last line printed.
func (f *fileScan) printLine(text []byte, lineno, offset int64, sep byte) {
	if f.s.contextual() && f.s.printedAny && (f.lastOut == 0 || lineno > f.lastOut+1) {
		f.s.writeGroupSeparator()
	}
	f.lastOut = lineno
	f.s.printedAny = true
	f.s.writeRecord(f.name, lineno, offset, sep, text)
}

// finish prints what is printed once a file is read: its name under -l
// or -L, its count under -c.
func (f *fileScan) finish() {
	o := f.s.o
	switch {
	case o.quiet:
	case o.listMatch:
		if f.count > 0 {
			f.s.writeName(f.name)
		}
	case o.listNoMatch:
		if f.count == 0 {
			f.s.selected = true
			f.s.writeName(f.name)
		}
	case o.count:
		f.s.writeCount(f.name, f.count)
	}
}
