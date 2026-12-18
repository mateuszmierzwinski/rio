package lines

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const tacUsage = "tac [-b] [-s separator] [file]..."

// tacTool writes each input's records in reverse order. Like GNU's, it
// holds a whole input at once: the last record is needed first.
type tacTool struct{}

// Run is tac.
func (tacTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("tac", tacUsage, env.Stderr)
	var before bool
	var sep string
	boolFlag(fs, &before, "b", "before", "attach the separator before each record")
	stringFlag(fs, &sep, "s", "separator", "\n", "use this string as the separator")
	files, err := getopt.Parse(fs, args, "b", "s")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	s := newSession(ctx, env, "tac")
	if sep == "" {
		return s.report(ErrEmptySeparator)
	}
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		data, err := io.ReadAll(r)
		recs := splitRecords(data, []byte(sep), before)
		for i := len(recs) - 1; i >= 0; i-- {
			_, _ = s.out.Write(recs[i])
		}
		return err
	}))
}
