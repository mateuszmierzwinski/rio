package sed

import (
	"bufio"
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// listEscapes are the l command's names for control characters.
var listEscapes = map[byte]string{
	'\\': `\\`, '\a': `\a`, '\b': `\b`, '\f': `\f`, '\n': `\n`, '\r': `\r`, '\t': `\t`, '\v': `\v`,
}

// output is one place sed writes: standard output, a w file or -i's
// temporary file. missing records a last line written without its newline,
// which GNU adds back before anything else is written after it.
type output struct {
	w       *bufio.Writer
	closer  io.Closer
	sep     byte
	missing bool
}

// newOutput buffers w; closer, when not nil, is closed with it.
func newOutput(w io.Writer, closer io.Closer, sep byte) *output {
	return &output{w: bufio.NewWriter(w), closer: closer, sep: sep}
}

// writeLine writes a pattern space: with its line end when the input line
// had one.
func (o *output) writeLine(text string, nl bool) {
	o.write(text)
	if nl {
		_ = o.w.WriteByte(o.sep)
	} else {
		o.missing = true
	}
}

// write writes text after any missing line end.
func (o *output) write(text string) {
	if o.missing {
		_ = o.w.WriteByte(o.sep)
		o.missing = false
	}
	_, _ = o.w.WriteString(text)
}

// copyFrom writes all of r, for the r command.
func (o *output) copyFrom(r io.Reader) {
	o.write("")
	_, _ = io.Copy(o.w, r)
}

// flush writes out what is buffered; the first write error stays.
func (o *output) flush() error { return o.w.Flush() }

// close flushes and closes the file.
func (o *output) close() error {
	err := o.flush()
	if o.closer != nil {
		if cerr := o.closer.Close(); err == nil {
			err = cerr
		}
	}
	return err
}

// formatList is the l command's form of s: \\, \n and kin, other
// unprintable bytes in octal, lines wrapped before width with a trailing
// \ (width 0 or 1: never), and $ at the end.
func formatList(s string, width int) string {
	var b strings.Builder
	col := 0
	for i := 0; i < len(s); i++ {
		piece := listPiece(s[i])
		if width > 1 && col+len(piece) > width-1 {
			b.WriteString("\\\n")
			col = 0
		}
		b.WriteString(piece)
		col += len(piece)
	}
	b.WriteString("$\n")
	return b.String()
}

// listPiece is how l shows one byte.
func listPiece(c byte) string {
	if e, ok := listEscapes[c]; ok {
		return e
	}
	if c < ' ' || c > '~' {
		return fmt.Sprintf("\\%03o", c)
	}
	return string(c)
}

// formatScriptError is a script error as GNU places it: "-e expression
// #N, char M: msg" or "file F line L: msg".
func formatScriptError(err error, src string, chunks []chunk) string {
	se, ok := err.(*scriptError)
	if !ok || !se.located || len(chunks) == 0 {
		return err.Error()
	}
	c := chunks[0]
	for _, k := range chunks {
		if k.start <= se.pos {
			c = k
		}
	}
	pos := min(max(se.pos, c.start), len(src))
	if c.file != "" {
		return fmt.Sprintf("file %s line %d: %s", c.file, strings.Count(src[c.start:pos], "\n")+1, se.msg)
	}
	return fmt.Sprintf("-e expression #%d, char %d: %s", c.expr, pos-c.start, se.msg)
}

// reportScriptError prints a script error and returns GNU's status for one.
func reportScriptError(env *coreutils.Env, err error, src string, chunks []chunk) int {
	_, _ = fmt.Fprintf(env.Stderr, "sed: %s\n", formatScriptError(err, src, chunks))
	return exitBadUsage
}
