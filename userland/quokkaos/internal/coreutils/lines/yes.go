package lines

import (
	"context"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// yesBlock is how much yes writes at once: its line repeated to about 8 KiB.
const yesBlock = 8 << 10

// yesTool writes its operands (or "y") as a line, again and again, until
// the context ends or standard output fails.
type yesTool struct{}

// Run is yes.
func (yesTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	block := yesLines(args)
	for ctx.Err() == nil {
		if _, err := env.Stdout.Write(block); err != nil {
			return coreutils.Report(env, "yes", fmt.Errorf("standard output: %s", coreutils.ErrText(err)))
		}
		coreutils.Flush(env)
	}
	return 0
}

// yesLines is yes's line — its words, or "y" — repeated to fill a block.
func yesLines(words []string) []byte {
	line := "y\n"
	if len(words) > 0 {
		line = strings.Join(words, " ") + "\n"
	}
	return []byte(strings.Repeat(line, max(1, yesBlock/len(line))))
}
