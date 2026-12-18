package fileops

import (
	"context"
	"io/fs"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const rmUsage = "rm [-rRfdv] [--no-preserve-root] FILE..."

// rmTool removes files and directories, as GNU rm. It never follows a
// symbolic link: each entry is Lstat'ed, so a link inside a tree is
// removed as a link and its target is left alone.
type rmTool struct{}

// remover removes one operand at a time; it is also mv's second half when
// a move had to copy.
type remover struct {
	ctx  context.Context
	env  *coreutils.Env
	name string
	o    rmOptions
}

// Run removes each operand.
func (rmTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseRm(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if o.interactive || o.interactiveOnce {
		return failPlain(env, "rm", "interactive prompts are not supported here; remove -i/-I")
	}
	if len(operands) == 0 {
		if o.force {
			return 0
		}
		return usageFail(env, "rm", "missing operand")
	}
	r := remover{ctx: ctx, env: env, name: "rm", o: o}
	status := 0
	for _, p := range operands {
		status |= r.removeOperand(p)
	}
	return status
}

// parseRm reads rm's options.
func parseRm(env *coreutils.Env, args []string) (rmOptions, []string, error) {
	var o rmOptions
	fs := getopt.NewFlagSet("rm", rmUsage, env.Stderr)
	fs.BoolVar(&o.recursive, "r", false, "remove directories and their contents")
	fs.BoolVar(&o.recursive, "R", false, "same as -r")
	fs.BoolVar(&o.recursive, "recursive", false, "same as -r")
	fs.BoolVar(&o.force, "f", false, "ignore missing files, never prompt")
	fs.BoolVar(&o.force, "force", false, "same as -f")
	fs.BoolVar(&o.dirs, "d", false, "remove empty directories")
	fs.BoolVar(&o.verbose, "v", false, "explain what is being done")
	fs.BoolVar(&o.interactive, "i", false, "prompt before every removal (not supported)")
	fs.BoolVar(&o.interactiveOnce, "I", false, "prompt once (not supported)")
	fs.BoolVar(&o.noPreserveRoot, "no-preserve-root", false, "do not treat '/' specially")
	fs.BoolVar(&o.preserveRoot, "preserve-root", true, "refuse to remove '/' recursively (the default)")
	operands, err := getopt.Parse(fs, args, "rRfdviI", "")
	return o, operands, err
}

// removeOperand removes one operand, refusing "." and "..", and "/" under
// -r unless --no-preserve-root was given.
func (r remover) removeOperand(p string) int {
	if isDotOrDotDot(p) {
		return failPlain(r.env, r.name, "refusing to remove '.' or '..' directory: skipping "+coreutils.QuoteAlways(p))
	}
	if r.o.recursive && !r.o.noPreserveRoot && absPath(r.env.FS, p) == "/" {
		failPlain(r.env, r.name, "it is dangerous to operate recursively on '/'")
		return failPlain(r.env, r.name, "use --no-preserve-root to override this failsafe")
	}
	fi, err := r.env.FS.Lstat(p)
	if err != nil {
		return r.failed(p, err)
	}
	if fi.IsDir() && !r.o.recursive && !r.o.dirs {
		return fail(r.env, r.name, "cannot remove", p, syscall.EISDIR)
	}
	if !r.o.recursive {
		return r.visit(p, fi)
	}
	return r.removeTree(p, fi)
}

// removeTree removes p and, when it is a directory, everything below it,
// deepest first.
func (r remover) removeTree(p string, fi fs.FileInfo) int {
	return walkRun{ctx: r.ctx, env: r.env, name: r.name, postOrder: true, visitor: r}.walk(p, fi)
}

// visit removes one path; it is the walk's visitor.
func (r remover) visit(p string, fi fs.FileInfo) int {
	if err := r.env.FS.Remove(p); err != nil {
		return r.failed(p, err)
	}
	if !r.o.verbose {
		return 0
	}
	if fi.IsDir() {
		say(r.env, "removed directory %s", coreutils.QuoteAlways(p))
	} else {
		say(r.env, "removed %s", coreutils.QuoteAlways(p))
	}
	return 0
}

// failed reports a removal that failed; under -f a missing file is not an
// error.
func (r remover) failed(p string, err error) int {
	if r.o.force && isNotExist(err) {
		return 0
	}
	return fail(r.env, r.name, "cannot remove", p, err)
}
