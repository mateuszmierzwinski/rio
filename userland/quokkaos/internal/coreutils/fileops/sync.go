package fileops

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// syncTool flushes the file systems' buffers, as GNU sync. File operands
// are checked to exist; the kernel's sync(2) then flushes everything.
type syncTool struct{}

// Run syncs.
func (syncTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	var dataOnly, fileSystem bool
	fs := getopt.NewFlagSet("sync", "sync [-df] [FILE]...", env.Stderr)
	fs.BoolVar(&dataOnly, "d", false, "sync only file data (accepted)")
	fs.BoolVar(&fileSystem, "f", false, "sync the file systems holding the files (accepted)")
	operands, err := getopt.Parse(fs, args, "df", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	status := 0
	for _, p := range operands {
		if _, err := env.FS.Stat(p); err != nil {
			status |= fail(env, "sync", "error opening", p, err)
		}
	}
	env.Sys.Sync()
	return status
}
