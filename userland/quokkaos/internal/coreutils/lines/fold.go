package lines

import (
	"bytes"
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const foldUsage = "fold [-bs] [-w width] [file]..."

// foldTool wraps lines longer than a width, breaking at the last blank
// with -s.
type foldTool struct{}

// Run is fold.
func (foldTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "fold")
	f, files, err := parseFoldArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	f.out = s.out
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		err := eachUnit(r, f.bytes, f.add)
		_, _ = f.out.Write(f.line)
		f.line, f.col = f.line[:0], 0
		return err
	}))
}

// parseFoldArgs reads fold's options, the old "-N" width included.
func parseFoldArgs(env *coreutils.Env, args []string) (*folder, []string, error) {
	fs := getopt.NewFlagSet("fold", foldUsage, env.Stderr)
	f := &folder{}
	var width string
	boolFlag(fs, &f.bytes, "b", "bytes", "count bytes rather than columns")
	boolFlag(fs, &f.spaces, "s", "spaces", "break at spaces")
	stringFlag(fs, &width, "w", "width", "80", "use this many columns")
	files, err := getopt.Parse(fs, rewriteObsoleteCount(args, "w"), "bs", "w")
	if err != nil {
		return nil, nil, err
	}
	n, err := parseCount(width)
	if err != nil || n < 1 {
		return nil, nil, invalidValueError{what: "invalid number of columns", value: width, class: ErrInvalidCount}
	}
	f.width = int(min(n, int64(int(^uint(0)>>1))))
	return f, files, nil
}

// add takes one character: a newline ends the line; one that would pass
// the width first breaks the line (at its last blank with -s) — unless the
// line is empty, where it is written however wide it is.
func (f *folder) add(unit []byte, r rune) error {
	if r == '\n' {
		f.breakLine(len(f.line))
		return writeErr(f.out)
	}
	for {
		col := foldColumn(f.col, r, f.bytes)
		if col <= f.width || len(f.line) == 0 {
			f.line, f.col = append(f.line, unit...), col
			return nil
		}
		if !f.spaces || !f.breakAtBlank() {
			f.breakLine(len(f.line))
		}
	}
}

// breakAtBlank breaks the line after its last blank, keeping what follows
// for the next line; false when the line has no blank.
func (f *folder) breakAtBlank() bool {
	i := bytes.LastIndexAny(f.line, " \t")
	if i < 0 {
		return false
	}
	f.breakLine(i + 1)
	return true
}

// breakLine writes the line's first n bytes and a newline, and keeps the
// rest as the start of the next line.
func (f *folder) breakLine(n int) {
	_, _ = f.out.Write(f.line[:n])
	_ = f.out.WriteByte('\n')
	f.line = append(f.line[:0], f.line[n:]...)
	f.col = lineColumn(f.line, f.bytes)
}
