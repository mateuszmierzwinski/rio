package fields

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// outputPerm is the mode a created output file asks for, before the umask.
const outputPerm = 0o666

// usageError prints "name: err" and GNU's --help hint, and returns status 2.
func usageError(env *coreutils.Env, name string, err error) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %v\nTry '%s --help' for more information.\n", name, err, name)
	return 2
}

// reportErr prints err as "name: file: reason" when it is about a file,
// "name: reason" otherwise, with control characters in the file name
// escaped; it returns status 1.
func reportErr(env *coreutils.Env, name string, err error) int {
	var pe *fs.PathError
	if errors.As(err, &pe) {
		return coreutils.ReportFile(env, name, pe.Path, pe.Err)
	}
	return coreutils.Report(env, name, err)
}

// openOutput creates or truncates file through env's file system.
func openOutput(env *coreutils.Env, file string) (io.WriteCloser, error) {
	return env.FS.OpenFile(file, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, outputPerm)
}

// withOutput runs fn writing to file ("" for standard output) through a
// buffer, which it flushes; a file it closes.
func withOutput(env *coreutils.Env, file string, fn func(w *bufio.Writer) error) error {
	dst := env.Stdout
	if file != "" {
		f, err := openOutput(env, file)
		if err != nil {
			return err
		}
		defer func() { _ = f.Close() }()
		dst = f
	}
	w := bufio.NewWriter(dst)
	if err := fn(w); err != nil {
		_ = w.Flush()
		return err
	}
	return w.Flush()
}

// writeRecord writes rec and its delimiter.
func writeRecord(w *bufio.Writer, rec string, delim byte) {
	_, _ = w.WriteString(rec)
	_ = w.WriteByte(delim)
}

// writeRecords writes each of recs with its delimiter.
func writeRecords(w *bufio.Writer, recs []string, delim byte) {
	for _, r := range recs {
		writeRecord(w, r, delim)
	}
}

// writeAll is a withOutput body writing every one of recs.
func writeAll(recs []string, delim byte) func(w *bufio.Writer) error {
	return func(w *bufio.Writer) error {
		writeRecords(w, recs, delim)
		return nil
	}
}
