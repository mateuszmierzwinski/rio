package lines

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// revTool writes each line with its characters reversed, util-linux's rev.
type revTool struct{}

// Run is rev.
func (revTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("rev", "rev [file]...", env.Stderr)
	files, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	s := newSession(ctx, env, "rev")
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		return coreutils.EachLine(r, func(line string, last bool) error {
			_, _ = s.out.WriteString(reverseRunes(line))
			if !last {
				_ = s.out.WriteByte('\n')
			}
			return writeErr(s.out)
		})
	}))
}
