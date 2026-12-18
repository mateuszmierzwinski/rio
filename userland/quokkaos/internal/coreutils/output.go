package coreutils

import "fmt"

// Report prints "name: err" to standard error, as every command words a
// failure (an errno as GNU words it), and returns status 1.
func Report(env *Env, name string, err error) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s\n", name, ErrText(err))
	return 1
}

// ReportFile is Report about one operand: "name: file: err", the file quoted
// when it needs to be (Quote) and an errno worded as GNU words it (ErrText).
func ReportFile(env *Env, name, file string, err error) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s: %s\n", name, Quote(file), ErrText(err))
	return 1
}

// flusher is a buffered standard output.
type flusher interface{ Flush() error }

// Flush writes out what standard output holds, when it is buffered (a pipe
// or a file: cmd/coreutils buffers those). A command that waits for more
// input with output pending — tail -f before its poll — calls it, so a
// reader on the other end of a pipe is not kept waiting for a full buffer.
func Flush(env *Env) {
	if f, ok := env.Stdout.(flusher); ok {
		_ = f.Flush()
	}
}
