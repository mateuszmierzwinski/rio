package grep

import (
	"fmt"
	"io"
	"strconv"
)

// writeRecord writes one output line: its prefix, text and terminator
// (a NUL under -z), flushed at once under --line-buffered.
func (s *session) writeRecord(name string, lineno, offset int64, sep byte, text []byte) {
	s.writePrefix(name, lineno, offset, sep, len(text) > 0)
	_, _ = s.out.Write(text)
	_ = s.out.WriteByte(s.eol)
	if s.o.lineBuffered {
		_ = s.out.Flush()
	}
}

// writePrefix writes what goes before a line: the file name, -n's line
// number and -b's byte offset, each followed by sep (a NUL after the name
// under -Z), and -T's tab before non-empty text.
func (s *session) writePrefix(name string, lineno, offset int64, sep byte, nonEmpty bool) {
	if s.showNames {
		s.writeNameSep(name, sep)
	}
	if s.o.lineNumber {
		s.writeNumber(lineno, sep)
	}
	if s.o.byteOffset {
		s.writeNumber(offset, sep)
	}
	if s.o.initialTab && nonEmpty && (s.showNames || s.o.lineNumber || s.o.byteOffset) {
		_ = s.out.WriteByte('\t')
	}
}

// writeNameSep writes a file name and its separator: sep, or a NUL under -Z.
func (s *session) writeNameSep(name string, sep byte) {
	_, _ = s.out.WriteString(name)
	if s.o.nullName {
		sep = 0
	}
	_ = s.out.WriteByte(sep)
}

// writeNumber writes a line number or offset and its separator.
func (s *session) writeNumber(n int64, sep byte) {
	_, _ = s.out.WriteString(strconv.FormatInt(n, 10))
	_ = s.out.WriteByte(sep)
}

// writeName writes a file name for -l and -L: a newline after it, or a
// NUL under -Z.
func (s *session) writeName(name string) {
	_, _ = s.out.WriteString(name)
	if s.o.nullName {
		_ = s.out.WriteByte(0)
		return
	}
	_ = s.out.WriteByte('\n')
}

// writeCount writes -c's count, after the file name when names are shown.
func (s *session) writeCount(name string, n int64) {
	if s.showNames {
		s.writeNameSep(name, ':')
	}
	_, _ = fmt.Fprintf(s.out, "%d\n", n)
}

// writeGroupSeparator writes the "--" between context groups that do not
// touch.
func (s *session) writeGroupSeparator() {
	_, _ = s.out.WriteString("--\n")
}

// writeBinaryMatch writes GNU's notice for a binary file with a selected
// line, in place of the line.
func (s *session) writeBinaryMatch(name string) {
	_, _ = fmt.Fprintf(s.out, "Binary file %s matches\n", name)
}

// writeUsageHint is GNU's answer to a command line with no pattern.
func writeUsageHint(w io.Writer) {
	_, _ = fmt.Fprintf(w, "Usage: %s\nTry 'grep --help' for more information.\n", grepUsage)
}
