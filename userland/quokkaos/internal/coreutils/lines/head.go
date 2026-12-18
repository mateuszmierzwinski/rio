package lines

import (
	"bufio"
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const headUsage = "head [-qv] [-n [-]N | -c [-]N] [file]..."

// headTool writes the first lines (or bytes) of each input, or all but the
// last ones with a negative count.
type headTool struct{}

// Run is head.
func (headTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "head")
	o, files, err := parseHeadArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	first := true
	return s.finish(s.each(files, func(r io.Reader, file string) error {
		if o.headers {
			_ = writeHeader(s.out, file, first)
			first = false
		}
		return o.copy(s.out, r)
	}))
}

// parseHeadArgs reads head's options, the old "-N" form included.
func parseHeadArgs(env *coreutils.Env, args []string) (headOptions, []string, error) {
	fs := getopt.NewFlagSet("head", headUsage, env.Stderr)
	var cf countFlags
	cf.bind(fs)
	files, err := getopt.Parse(fs, rewriteObsoleteCount(args, "n"), "qv", "nc")
	if err != nil {
		return headOptions{}, nil, err
	}
	c, err := cf.count()
	o := headOptions{count: c.n, bytes: cf.byteMode(), allButLast: c.sign == '-', headers: cf.headers(len(files))}
	return o, files, err
}

// copy writes what head keeps of r.
func (o headOptions) copy(w io.Writer, r io.Reader) error {
	switch {
	case o.bytes && o.allButLast:
		return copyAllButLastBytes(w, r, o.count)
	case o.bytes:
		return copyFirstBytes(w, r, o.count)
	case o.allButLast:
		return copyAllButLastLines(w, r, o.count)
	}
	return copyFirstLines(w, bufio.NewReaderSize(r, bufSize), o.count)
}
