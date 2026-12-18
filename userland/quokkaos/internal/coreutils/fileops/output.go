package fileops

import (
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// fail reports one operand as GNU words it, "cmd: cannot remove 'x': err",
// and returns status 1.
func fail(env *coreutils.Env, name, action, p string, err error) int {
	return failPlain(env, name, action+" "+coreutils.QuoteAlways(p)+": "+coreutils.ErrText(err))
}

// failPlain reports "cmd: msg" and returns status 1.
func failPlain(env *coreutils.Env, name, msg string) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s\n", name, msg)
	return 1
}

// usageFail reports an operand error with GNU's pointer to --help, and
// returns status 1 as GNU does.
func usageFail(env *coreutils.Env, name, msg string) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s\nTry '%s --help' for more information.\n", name, msg, name)
	return 1
}

// say prints one line of -v output.
func say(env *coreutils.Env, format string, args ...any) {
	_, _ = fmt.Fprintf(env.Stdout, format+"\n", args...)
}

// sayArrow prints cp's, ln's and install's -v line: 'from' -> 'to' (or
// => for a hard link).
func sayArrow(env *coreutils.Env, from, arrow, to string) {
	say(env, "%s %s %s", coreutils.QuoteAlways(from), arrow, coreutils.QuoteAlways(to))
}

// writeModeChange prints chmod -v's line for one file: changed, or
// retained when the mode did not move.
func writeModeChange(w io.Writer, p string, before, after uint32) {
	if before == after {
		_, _ = fmt.Fprintf(w, "mode of %s retained as %04o (%s)\n", coreutils.QuoteAlways(p), after, modeString(after))
		return
	}
	_, _ = fmt.Fprintf(w, "mode of %s changed from %04o (%s) to %04o (%s)\n", coreutils.QuoteAlways(p), before,
		modeString(before), after, modeString(after))
}

// writeOwnerChange prints chown's or chgrp's -v line; what is "ownership"
// or "group", and before and after are the names as chown shows them.
func writeOwnerChange(w io.Writer, what, p, before, after string) {
	if before == after {
		_, _ = fmt.Fprintf(w, "%s of %s retained as %s\n", what, coreutils.QuoteAlways(p), after)
		return
	}
	_, _ = fmt.Fprintf(w, "changed %s of %s from %s to %s\n", what, coreutils.QuoteAlways(p), before, after)
}

// writeDDSummary prints dd's closing lines to w as GNU does: the records,
// then (unless noxfer) the bytes, the time and the rate.
func writeDDSummary(w io.Writer, st ddStats, status string, seconds float64) {
	if status == "none" {
		return
	}
	_, _ = fmt.Fprintf(w, "%d+%d records in\n%d+%d records out\n", st.fullIn, st.partIn, st.fullOut, st.partOut)
	if status == "noxfer" {
		return
	}
	_, _ = fmt.Fprintf(w, "%s copied, %s s, %s\n", ddBytes(st.bytes), formatSeconds(seconds), ddRate(st.bytes, seconds))
}

// ddBytes is "N bytes (1.0 kB, 1000 B)" as dd prints it: the scaled
// sizes only where a prefix was needed, "1 byte" in the singular.
func ddBytes(n int64) string {
	si, siPrefixed := humanSize(float64(n), 1000)
	iec, iecPrefixed := humanSize(float64(n), 1024)
	switch {
	case n == 1:
		return "1 byte"
	case !siPrefixed:
		return fmt.Sprintf("%d bytes", n)
	case !iecPrefixed:
		return fmt.Sprintf("%d bytes (%s)", n, si)
	}
	return fmt.Sprintf("%d bytes (%s, %s)", n, si, iec)
}

// ddRate is the transfer rate, "Infinity B/s" when no time passed.
func ddRate(n int64, seconds float64) string {
	if seconds <= 0 {
		return "Infinity B/s"
	}
	rate, _ := humanSize(float64(n)/seconds, 1000)
	return rate + "/s"
}
