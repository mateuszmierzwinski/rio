package fields

import (
	"bufio"
	"context"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const pasteUsage = "paste [OPTION]... [FILE]..."

// pasteTool is paste: it joins the inputs' corresponding lines side by
// side, or (-s) each input's lines into one.
type pasteTool struct{}

// Run pastes, streaming a line of each input at a time.
func (pasteTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("paste", pasteUsage, env.Stderr)
	var serial bool
	list := "\\t"
	boolOption(fs, &serial, "paste one file at a time instead of in parallel", "s", "serial")
	for _, n := range []string{"d", "delimiters"} {
		fs.StringVar(&list, n, list, "reuse characters from LIST instead of TABs")
	}
	files, err := getopt.Parse(fs, args, "s", "d")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	delims, err := parseDelimList(list)
	if err != nil {
		return reportErr(env, "paste", err)
	}
	if len(files) == 0 {
		files = []string{coreutils.Stdin}
	}
	if serial {
		return pasteSerial(ctx, env, files, delims)
	}
	return pasteParallel(ctx, env, files, delims)
}

// pasteParallel writes a line made of every input's next line, delimited,
// until all are exhausted. A file that cannot be opened stops it first.
func pasteParallel(ctx context.Context, env *coreutils.Env, files []string, delims []string) int {
	set, err := openSources(env, files, '\n')
	if err != nil {
		return reportErr(env, "paste", err)
	}
	defer set.close()
	w := bufio.NewWriter(env.Stdout)
	defer func() { _ = w.Flush() }()
	for {
		row, more, err := pasteRow(ctx, set.sources, delims)
		if err != nil {
			return reportErr(env, "paste", err)
		}
		if !more {
			return 0
		}
		writeRecord(w, row, '\n')
	}
}

// pasteRow is the next line of each source, joined by the cycled
// delimiters; more is false when every source has ended.
func pasteRow(ctx context.Context, sources []*recordSource, delims []string) (string, bool, error) {
	var b strings.Builder
	more := false
	for i, src := range sources {
		line, ok, err := src.next(ctx)
		if err != nil {
			return "", false, err
		}
		more = more || ok
		b.WriteString(line)
		if i < len(sources)-1 {
			b.WriteString(delims[i%len(delims)])
		}
	}
	return b.String(), more, nil
}

// pasteSerial writes each input's lines as one line, joined by the cycled
// delimiters (the cycle restarting for each input).
func pasteSerial(ctx context.Context, env *coreutils.Env, files []string, delims []string) int {
	w := bufio.NewWriter(env.Stdout)
	defer func() { _ = w.Flush() }()
	return coreutils.ForEachInput(env, "paste", files, func(r io.Reader, _ string) error {
		n := 0
		err := eachRecord(ctx, r, '\n', func(line string) error {
			if n > 0 {
				_, _ = w.WriteString(delims[(n-1)%len(delims)])
			}
			_, _ = w.WriteString(line)
			n++
			return nil
		})
		_ = w.WriteByte('\n')
		return err
	})
}
