package lines

import (
	"bufio"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// spaces is a block writeSpaces writes from.
var spaces = []byte(strings.Repeat(" ", 64))

// displayName is how head, tail and wc name an operand: standard input
// spelled out, a file name made safe to print.
func displayName(file string) string {
	if file == coreutils.Stdin {
		return "standard input"
	}
	return coreutils.Printable(file)
}

// writeHeader is head's and tail's "==> file <==" line, with a blank line
// before every header but the first.
func writeHeader(w io.Writer, file string, first bool) error {
	prefix := "\n"
	if first {
		prefix = ""
	}
	_, err := io.WriteString(w, prefix+"==> "+displayName(file)+" <==\n")
	return err
}

// writeSpaces writes n spaces a block at a time, so a huge tab stop needs
// no buffer of its size.
func writeSpaces(w io.Writer, n int) error {
	for n > 0 {
		k := min(n, len(spaces))
		if _, err := w.Write(spaces[:k]); err != nil {
			return err
		}
		n -= k
	}
	return nil
}

// formatCounts is one line of wc: the selected counts right-aligned in
// width columns, separated by one space, then the name when there is one.
func formatCounts(c wcCounts, sel wcSelection, width int, name string) string {
	var fields []string
	for _, v := range sel.values(c) {
		fields = append(fields, padLeft(strconv.FormatInt(v, 10), width))
	}
	if name != "" {
		fields = append(fields, name)
	}
	return strings.Join(fields, " ") + "\n"
}

// padLeft is s right-aligned in width columns.
func padLeft(s string, width int) string {
	if len(s) >= width {
		return s
	}
	return strings.Repeat(" ", width-len(s)) + s
}

// writeErr is the error a buffered writer has kept from a failed write,
// so a loop stops producing output nobody can receive.
func writeErr(w *bufio.Writer) error {
	_, err := w.Write(nil)
	return err
}

// catNumber is cat -n's line number: six columns, right-aligned, and a tab.
func catNumber(n int64) string {
	return padLeft(strconv.FormatInt(n, 10), 6) + "\t"
}
