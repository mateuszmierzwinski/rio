package fileops

import (
	"context"
	"io/fs"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const chmodUsage = "chmod [-Rvcf] MODE[,MODE]... FILE... | chmod [-Rvcf] --reference=RFILE FILE..."

// chmodTool changes files' modes, as GNU chmod. Under -R it walks with
// Lstat and leaves symbolic links alone, so a link inside the tree can
// never redirect it onto a file outside.
type chmodTool struct{}

// chmodder applies one mode (or a reference file's) to each path.
type chmodder struct {
	env  *coreutils.Env
	o    chmodOptions
	mode fileMode
}

// Run changes each operand's mode.
func (chmodTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, modeText, files, err := parseChmod(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	ch, status := newChmodder(env, o, modeText)
	if status != 0 {
		return status
	}
	if len(files) == 0 {
		return usageFail(env, "chmod", missingAfter(modeText))
	}
	for _, f := range files {
		status |= ch.changeOperand(ctx, f)
	}
	return status
}

// parseChmod reads chmod's options and splits the mode from the files; a
// mode such as -w is taken out first, as it would read as an option.
func parseChmod(env *coreutils.Env, args []string) (chmodOptions, string, []string, error) {
	var o chmodOptions
	modeText, rest := takeDashMode(args)
	fs := getopt.NewFlagSet("chmod", chmodUsage, env.Stderr)
	fs.BoolVar(&o.recursive, "R", false, "change files and directories recursively")
	fs.BoolVar(&o.recursive, "recursive", false, "same as -R")
	fs.BoolVar(&o.verbose, "v", false, "print a line for every file processed")
	fs.BoolVar(&o.changes, "c", false, "like -v, but only when a change is made")
	fs.BoolVar(&o.quiet, "f", false, "suppress most error messages")
	fs.BoolVar(&o.quiet, "silent", false, "same as -f")
	fs.StringVar(&o.ref, "reference", "", "use RFILE's mode")
	operands, err := getopt.Parse(fs, rest, "Rvcf", "")
	if err != nil {
		return o, "", nil, err
	}
	if modeText == "" && o.ref == "" && len(operands) > 0 {
		modeText, operands = operands[0], operands[1:]
	}
	if modeText == "" && o.ref == "" {
		return o, "", nil, errMissing(env, "chmod")
	}
	return o, modeText, operands, nil
}

// newChmodder parses the mode, or reads the reference file's.
func newChmodder(env *coreutils.Env, o chmodOptions, modeText string) (chmodder, int) {
	ch := chmodder{env: env, o: o}
	if o.ref != "" {
		fi, err := env.FS.Stat(o.ref)
		if err != nil {
			return ch, fail(env, "chmod", "failed to get attributes of", o.ref, err)
		}
		ch.mode = fileMode{octal: true, value: fromFileMode(fi.Mode())}
		return ch, 0
	}
	m, err := parseMode(modeText)
	if err != nil {
		return ch, failPlain(env, "chmod", "invalid mode: "+coreutils.QuoteAlways(modeText))
	}
	ch.mode = m
	return ch, 0
}

// changeOperand changes one operand (following a link given on the
// command line, as GNU does) and, under -R, the tree below it.
func (ch chmodder) changeOperand(ctx context.Context, p string) int {
	fi, err := ch.env.FS.Stat(p)
	if err != nil {
		return ch.failed("cannot access", p, err)
	}
	if !ch.o.recursive {
		return ch.change(p, fi)
	}
	return walkRun{ctx: ctx, env: ch.env, name: "chmod", visitor: ch}.walk(p, fi)
}

// visit changes one path met while walking; a symbolic link is skipped.
func (ch chmodder) visit(p string, fi fs.FileInfo) int {
	if isSymlink(fi) {
		if ch.o.verbose {
			say(ch.env, "neither symbolic link %s nor referent has been changed", coreutils.QuoteAlways(p))
		}
		return 0
	}
	return ch.change(p, fi)
}

// change sets one file's mode and prints the -v or -c line.
func (ch chmodder) change(p string, fi fs.FileInfo) int {
	before := fromFileMode(fi.Mode())
	after := applyMode(ch.mode, before, fi.IsDir(), defaultUmask)
	if err := ch.env.FS.Chmod(p, toFileMode(after)); err != nil {
		return ch.failed("changing permissions of", p, err)
	}
	if ch.o.verbose || (ch.o.changes && before != after) {
		writeModeChange(ch.env.Stdout, p, before, after)
	}
	return 0
}

// failed reports an error unless -f; the status is 1 either way.
func (ch chmodder) failed(action, p string, err error) int {
	if ch.o.quiet {
		return 1
	}
	return fail(ch.env, "chmod", action, p, err)
}

// missingAfter is GNU's "missing operand" message, naming the operand it
// came after when there was one.
func missingAfter(op string) string {
	if op == "" {
		return "missing operand"
	}
	return "missing operand after " + coreutils.QuoteAlways(op)
}

// errMissing reports a missing operand and returns the usage error.
func errMissing(env *coreutils.Env, name string) error {
	usageFail(env, name, "missing operand")
	return errHandled
}
