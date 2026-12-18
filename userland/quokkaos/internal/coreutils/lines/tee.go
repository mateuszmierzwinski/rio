package lines

import (
	"context"
	"errors"
	"io"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const teeUsage = "tee [-aip] [file]..."

// teeTool copies standard input to standard output and to every file. An
// output that fails is reported and dropped; the rest keep receiving.
type teeTool struct{}

// Run is tee.
func (teeTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("tee", teeUsage, env.Stderr)
	var appendTo, ignoreInt, diagnose bool
	boolFlag(fs, &appendTo, "a", "append", "append to the files, do not overwrite")
	boolFlag(fs, &ignoreInt, "i", "ignore-interrupts", "(ignored: interrupts are the shell's)")
	boolFlag(fs, &diagnose, "p", "", "(accepted: write errors are always diagnosed)")
	files, err := getopt.Parse(fs, args, "aip", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	s := newSession(ctx, env, "tee")
	sinks, status := openSinks(s, files, appendTo)
	defer closeSinks(sinks)
	return max(status, s.copyToSinks(sinks))
}

// openSinks is standard output and every file opened for writing —
// truncated, or appended to with appendTo; a file that cannot be opened is
// reported and status is 1.
func openSinks(s *session, files []string, appendTo bool) ([]teeSink, int) {
	flags := os.O_WRONLY | os.O_CREATE | os.O_TRUNC
	if appendTo {
		flags = os.O_WRONLY | os.O_CREATE | os.O_APPEND
	}
	sinks := []teeSink{{name: "standard output", w: s.env.Stdout}}
	status := 0
	for _, f := range files {
		w, err := s.env.FS.OpenFile(f, flags, 0o666)
		if err != nil {
			status = s.reportFile(f, err)
			continue
		}
		sinks = append(sinks, teeSink{name: f, w: w, closer: w})
	}
	return sinks, status
}

// closeSinks closes the files openSinks opened.
func closeSinks(sinks []teeSink) {
	for _, k := range sinks {
		if k.closer != nil {
			_ = k.closer.Close()
		}
	}
}

// copyToSinks reads standard input to its end and writes each piece to
// every sink still working, flushing standard output before every read.
func (s *session) copyToSinks(sinks []teeSink) int {
	buf := make([]byte, bufSize)
	in := pollReader{ctx: s.ctx, r: s.env.Stdin, before: func() { coreutils.Flush(s.env) }}
	status := 0
	for {
		n, err := in.Read(buf)
		sinks = s.writeSinks(sinks, buf[:n], &status)
		if errors.Is(err, io.EOF) || isCanceled(err) {
			return status
		}
		if err != nil {
			return s.reportFile(coreutils.Stdin, err)
		}
	}
}

// writeSinks writes p to every sink, reporting and dropping those that
// fail (status becomes 1), and returns the ones still working.
func (s *session) writeSinks(sinks []teeSink, p []byte, status *int) []teeSink {
	if len(p) == 0 {
		return sinks
	}
	kept := make([]teeSink, 0, len(sinks))
	for _, k := range sinks {
		if _, err := k.w.Write(p); err != nil {
			*status = coreutils.ReportFile(s.env, s.name, k.name, coreutils.CleanErr(err))
			continue
		}
		kept = append(kept, k)
	}
	return kept
}
