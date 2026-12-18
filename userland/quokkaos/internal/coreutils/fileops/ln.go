package fileops

import (
	"context"
	"path"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const lnUsage = "ln [-sfnvTr] [-t DIR] TARGET... [LINK_NAME|DIR]"

// lnTool makes links, as GNU ln: hard links, or symbolic ones under -s.
// Without -n a destination that is a link to a directory is treated as
// that directory (the new link goes inside it); with -n the link itself
// is the destination, and -f replaces it without touching the directory.
type lnTool struct{}

// linker makes one link at a time.
type linker struct {
	env *coreutils.Env
	o   lnOptions
}

// Run makes each link.
func (lnTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseLn(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if o.relative && !o.symbolic {
		return usageFail(env, "ln", "cannot do --relative without --symbolic")
	}
	if len(operands) == 1 && o.target.targetDir == "" && !o.target.noTargetDir {
		operands = append(operands, ".")
	}
	plan, ok := planTransfers(env, "ln", operands, o.target)
	if !ok {
		return 1
	}
	l := linker{env: env, o: o}
	status := 0
	for _, t := range plan {
		status |= l.link(t)
	}
	return status
}

// parseLn reads ln's options.
func parseLn(env *coreutils.Env, args []string) (lnOptions, []string, error) {
	var o lnOptions
	fs := getopt.NewFlagSet("ln", lnUsage, env.Stderr)
	fs.BoolVar(&o.symbolic, "s", false, "make symbolic links instead of hard links")
	fs.BoolVar(&o.symbolic, "symbolic", false, "same as -s")
	fs.BoolVar(&o.force, "f", false, "remove existing destination files")
	fs.BoolVar(&o.force, "force", false, "same as -f")
	fs.BoolVar(&o.target.noDeref, "n", false, "treat LINK_NAME as a normal file if it is a link to a directory")
	fs.BoolVar(&o.target.noDeref, "no-dereference", false, "same as -n")
	fs.BoolVar(&o.verbose, "v", false, "print the name of each linked file")
	fs.BoolVar(&o.relative, "r", false, "make symbolic links relative to the link's location")
	fs.BoolVar(&o.relative, "relative", false, "same as -r")
	fs.BoolVar(&o.target.noTargetDir, "T", false, "treat LINK_NAME as a normal file always")
	fs.StringVar(&o.target.targetDir, "t", "", "make the links in DIR")
	fs.StringVar(&o.target.targetDir, "target-directory", "", "same as -t")
	operands, err := getopt.Parse(fs, args, "sfnvrT", "t")
	return o, operands, err
}

// link makes one link, replacing an existing non-directory under -f.
func (l linker) link(t transfer) int {
	if status := l.clearDest(t); status != 0 {
		return status
	}
	if l.o.symbolic {
		return l.symlink(t)
	}
	if fi, err := l.env.FS.Stat(t.src); err == nil && fi.IsDir() {
		return failPlain(l.env, "ln", coreutils.QuoteAlways(t.src)+": hard link not allowed for directory")
	}
	if err := l.env.FS.Link(t.src, t.dst); err != nil {
		return fail(l.env, "ln", "failed to create hard link "+coreutils.QuoteAlways(t.dst)+" =>", t.src, err)
	}
	return l.announce(t.dst, "=>", t.src)
}

// symlink makes one symbolic link, relative to its directory under -r.
func (l linker) symlink(t transfer) int {
	target := t.src
	if l.o.relative {
		target = relPath(canonical(l.env.FS, path.Dir(absPath(l.env.FS, t.dst))), canonical(l.env.FS, t.src))
	}
	if err := l.env.FS.Symlink(target, t.dst); err != nil {
		return fail(l.env, "ln", "failed to create symbolic link", t.dst, err)
	}
	return l.announce(t.dst, "->", target)
}

// clearDest removes an existing destination under -f; without it, or when
// the destination is a directory, the link is refused.
func (l linker) clearDest(t transfer) int {
	fi, err := l.env.FS.Lstat(t.dst)
	if err != nil {
		return 0
	}
	if fi.IsDir() {
		return failPlain(l.env, "ln", coreutils.QuoteAlways(t.dst)+": cannot overwrite directory")
	}
	if !l.o.force {
		return fail(l.env, "ln", l.failAction(), t.dst, syscall.EEXIST)
	}
	if sfi, err := l.env.FS.Stat(l.sourceSeenFromLink(t)); err == nil && sameFile(sfi, fi) {
		return failPlain(l.env, "ln", coreutils.QuoteAlways(t.src)+" and "+coreutils.QuoteAlways(t.dst)+" are the same file")
	}
	if err := l.env.FS.Remove(t.dst); err != nil {
		return fail(l.env, "ln", "cannot remove", t.dst, err)
	}
	return 0
}

// failAction is GNU's wording of a link that could not be made.
func (l linker) failAction() string {
	if l.o.symbolic {
		return "failed to create symbolic link"
	}
	return "failed to create hard link"
}

// announce prints ln -v's line: 'link' -> 'target' ('=>' for hard links).
func (l linker) announce(name, arrow, target string) int {
	if l.o.verbose {
		sayArrow(l.env, name, arrow, target)
	}
	return 0
}

// sourceSeenFromLink is the file the new link would name: for a relative
// symbolic link, its target taken from the link's own directory.
func (l linker) sourceSeenFromLink(t transfer) string {
	if !l.o.symbolic || path.IsAbs(t.src) {
		return t.src
	}
	return path.Join(path.Dir(t.dst), t.src)
}
