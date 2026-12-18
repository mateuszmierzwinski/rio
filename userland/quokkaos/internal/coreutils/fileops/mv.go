package fileops

import (
	"context"
	"errors"
	"io/fs"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const mvUsage = "mv [-fnuvT] [-t DIR] SOURCE... DEST"

// mvTool moves (renames) files, as GNU mv: a rename, or across file
// systems (EXDEV) a copy with everything preserved and then a removal.
type mvTool struct{}

// mover moves one operand pair at a time.
type mover struct {
	ctx context.Context
	env *coreutils.Env
	o   mvOptions
}

// Run moves each source to the destination.
func (mvTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseMv(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	plan, ok := planTransfers(env, "mv", operands, o.target)
	if !ok {
		return 1
	}
	m := mover{ctx: ctx, env: env, o: o}
	status := 0
	for _, t := range plan {
		status |= m.move(t)
	}
	return status
}

// parseMv reads mv's options.
func parseMv(env *coreutils.Env, args []string) (mvOptions, []string, error) {
	var o mvOptions
	fs := getopt.NewFlagSet("mv", mvUsage, env.Stderr)
	fs.BoolVar(&o.force, "f", false, "do not prompt before overwriting")
	fs.BoolVar(&o.noClobber, "n", false, "do not overwrite an existing file")
	fs.BoolVar(&o.update, "u", false, "move only when the source is newer")
	fs.BoolVar(&o.verbose, "v", false, "explain what is being done")
	fs.BoolVar(&o.target.noTargetDir, "T", false, "treat DEST as a normal file")
	fs.StringVar(&o.target.targetDir, "t", "", "move all sources into DIR")
	fs.StringVar(&o.target.targetDir, "target-directory", "", "same as -t")
	operands, err := getopt.Parse(fs, args, "fnuvT", "t")
	return o, operands, err
}

// move moves one source, after GNU's checks: it must exist, must not be
// moved into itself, and must not replace a directory with a file or the
// other way round.
func (m mover) move(t transfer) int {
	sfi, err := m.env.FS.Lstat(t.src)
	if err != nil {
		return fail(m.env, "mv", "cannot stat", t.src, err)
	}
	if sfi.IsDir() && isInside(canonical(m.env.FS, t.src), canonical(m.env.FS, t.dst)) {
		return failPlain(m.env, "mv", "cannot move "+coreutils.QuoteAlways(t.src)+" to a subdirectory of itself, "+coreutils.QuoteAlways(t.dst))
	}
	if dfi, err := m.env.FS.Lstat(t.dst); err == nil {
		if skip, status := m.keepExisting(t, sfi, dfi); skip {
			return status
		}
	}
	return m.rename(t, sfi)
}

// keepExisting decides about a destination that exists.
func (m mover) keepExisting(t transfer, sfi, dfi fs.FileInfo) (bool, int) {
	switch {
	case sameFile(sfi, dfi):
		return true, failPlain(m.env, "mv", coreutils.QuoteAlways(t.src)+" and "+coreutils.QuoteAlways(t.dst)+" are the same file")
	case m.o.noClobber:
		return true, 0
	case m.o.update && !sfi.ModTime().After(dfi.ModTime()):
		return true, 0
	case dfi.IsDir() && !sfi.IsDir():
		return true, failPlain(m.env, "mv", "cannot overwrite directory "+coreutils.QuoteAlways(t.dst)+" with non-directory")
	case !dfi.IsDir() && sfi.IsDir():
		return true, failPlain(m.env, "mv", "cannot overwrite non-directory "+coreutils.QuoteAlways(t.dst)+" with directory "+coreutils.QuoteAlways(t.src))
	}
	return false, 0
}

// rename renames, falling back to copy and remove when the kernel says
// the two paths are on different file systems.
func (m mover) rename(t transfer, sfi fs.FileInfo) int {
	err := m.env.FS.Rename(t.src, t.dst)
	if errors.Is(err, syscall.EXDEV) {
		return m.copyAcross(t, sfi)
	}
	if err != nil {
		return fail(m.env, "mv", "cannot move "+coreutils.QuoteAlways(t.src)+" to", t.dst, err)
	}
	m.announce(t)
	return 0
}

// copyAcross is a move between file systems: the source is copied with
// its mode, owner and times, links kept as links, and removed only once
// the whole copy succeeded.
func (m mover) copyAcross(t transfer, sfi fs.FileInfo) int {
	if exists(m.env.FS, t.dst) && !sfi.IsDir() {
		_ = m.env.FS.Remove(t.dst)
	}
	all := preserveSet{mode: true, owner: true, times: true}
	c := copier{ctx: m.ctx, env: m.env, name: "mv", o: cpOptions{recursive: true, noDeref: true, preserve: all}}
	if status := c.copyItem(t.src, t.dst, sfi); status != 0 {
		return status
	}
	r := remover{ctx: m.ctx, env: m.env, name: "mv", o: rmOptions{recursive: true}}
	if status := r.removeTree(t.src, sfi); status != 0 {
		return status
	}
	m.announce(t)
	return 0
}

// announce prints mv -v's line.
func (m mover) announce(t transfer) {
	if m.o.verbose {
		say(m.env, "renamed %s -> %s", coreutils.QuoteAlways(t.src), coreutils.QuoteAlways(t.dst))
	}
}
