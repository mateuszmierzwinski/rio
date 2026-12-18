package codec

import (
	"bufio"
	"errors"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// reportArgError reports a command line error and returns its status: a
// worded usage error is printed with GNU's "Try --help" line and is 2, as
// is one the flag package already printed; a bad option value is 1.
func reportArgError(env *coreutils.Env, name string, err error) int {
	var ue usageError
	switch {
	case errors.As(err, &ue):
		printMessage(env, name, ue.msg)
		printMessage(env, "Try '"+name+" --help' for more information.", "")
		return 2
	case errors.Is(err, getopt.ErrUsage):
		return 2
	}
	return coreutils.Report(env, name, err)
}

// printMessage prints "name: msg" to standard error, or name alone when
// msg is empty.
func printMessage(env *coreutils.Env, name, msg string) {
	if msg != "" {
		name += ": " + msg
	}
	_, _ = io.WriteString(env.Stderr, name+"\n")
}

// formatDigestLine is one line of a digest command's output: GNU's
// "DIGEST  name" ("DIGEST *name" in binary mode) or, with --tag, BSD's
// "TAG (name) = DIGEST"; a backslash leads it when the name is escaped.
func formatDigestLine(tag, digest, name string, bsd, binary bool) string {
	shown, escaped := escapeName(name)
	lead := ""
	if escaped {
		lead = "\\"
	}
	if bsd {
		return lead + tag + " (" + shown + ") = " + digest + "\n"
	}
	marker := " "
	if binary {
		marker = "*"
	}
	return lead + digest + " " + marker + shown + "\n"
}

// formatCheckResult is one -c result: "name: OK", "name: FAILED" …, the
// name escaped (and the line led by a backslash) as in a digest line.
func formatCheckResult(name, word string) string {
	shown, escaped := escapeName(name)
	if escaped {
		shown = "\\" + shown
	}
	return shown + ": " + word + "\n"
}

// countWarning is a -c closing warning: "WARNING: 1 line is improperly
// formatted", "WARNING: 2 lines are …".
func countWarning(n int, one, many, what string) string {
	noun := many
	if n == 1 {
		noun = one
	}
	return "WARNING: " + strconv.Itoa(n) + " " + noun + " " + what
}

// formatSumLine is sum's or cksum's line: the numbers, then the operand's
// name when operands were given.
func formatSumLine(numbers, file string, named bool) string {
	if named {
		return numbers + " " + file + "\n"
	}
	return numbers + "\n"
}

// formatAddress is an od offset in -A's radix and width ("" for -A n).
func formatAddress(addr addressFormat, offset uint64) string {
	if addr.width == 0 {
		return ""
	}
	return zeroPad(strconv.FormatUint(offset, addr.base), addr.width)
}

// writeOdLines prints one block of n bytes: a line per type, the first
// led by the offset and the others by as many spaces.
func writeOdLines(w *bufio.Writer, o odOptions, offset uint64, block []byte, n int) {
	for i, s := range o.specs {
		if i == 0 {
			_, _ = w.WriteString(formatAddress(o.addr, offset))
		} else {
			_, _ = w.WriteString(strings.Repeat(" ", o.addr.width))
		}
		writeOdFields(w, s, block, n)
		if s.trailer {
			writeOdTrailer(w, s, block, n)
		}
		_ = w.WriteByte('\n')
	}
}

// writeOdFields prints the values of n bytes (the last zero-filled to a
// whole value) in one type, the type's padding spread over its fields from
// the left as GNU spreads it.
func writeOdFields(w *bufio.Writer, s odSpec, block []byte, n int) {
	fields := len(block) / s.size
	shown := (n + s.size - 1) / s.size
	padLeftOver := s.pad
	for i := 0; i < shown; i++ {
		next := s.pad * (fields - i - 1) / fields
		v := littleEndian(block[i*s.size : (i+1)*s.size])
		_, _ = w.WriteString(padLeft(s.kind.Render(v, s.size), padLeftOver-next+s.width))
		padLeftOver = next
	}
}

// writeOdTrailer prints the z suffix's ">text<", the line's printable
// bytes, after padding a short line out to full width.
func writeOdTrailer(w *bufio.Writer, s odSpec, block []byte, n int) {
	fields := len(block) / s.size
	blank := (len(block) - n) / s.size
	_, _ = w.WriteString(strings.Repeat(" ", blank*s.width+s.pad*blank/fields))
	_, _ = w.WriteString("  >" + printableText(block[:n]) + "<")
}
