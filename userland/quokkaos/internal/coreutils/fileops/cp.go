package fileops

import (
	"context"
	"flag"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const cpUsage = "cp [-rRapfnuvLPdlsT] [--preserve[=LIST]] [-t DIR] SOURCE... DEST"

// cpTool copies files and directories, as GNU cp.
type cpTool struct{}

// Run copies each source to the destination.
func (cpTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseCp(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	plan, ok := planTransfers(env, "cp", operands, o.target)
	if !ok {
		return 1
	}
	c := copier{ctx: ctx, env: env, name: "cp", o: o}
	status := 0
	for _, t := range plan {
		status |= c.copyTop(t)
	}
	return status
}

// parseCp reads cp's options; -a is -dR --preserve=all, -d is -P, -p is
// --preserve=mode,ownership,timestamps.
func parseCp(env *coreutils.Env, args []string) (cpOptions, []string, error) {
	var o cpOptions
	var archive, noDerefD, keep bool
	var preserveList string
	fs := getopt.NewFlagSet("cp", cpUsage, env.Stderr)
	bindCpFlags(fs, &o)
	fs.BoolVar(&o.recursive, "r", false, "copy directories recursively")
	fs.BoolVar(&o.recursive, "R", false, "same as -r")
	fs.BoolVar(&archive, "a", false, "same as -dR --preserve=all")
	fs.BoolVar(&noDerefD, "d", false, "same as -P")
	fs.BoolVar(&keep, "p", false, "same as --preserve=mode,ownership,timestamps")
	fs.StringVar(&preserveList, "preserve", "", "preserve the attributes listed")
	operands, err := getopt.Parse(fs, expandBarePreserve(args), "rRapfnuvLPdlsT", "t")
	if err != nil {
		return o, nil, err
	}
	o.recursive = o.recursive || archive
	o.noDeref = (o.noDeref || noDerefD || archive) && !o.deref
	return finishCpPreserve(env, o, preserveList, keep || archive, operands)
}

// bindCpFlags declares cp's options that map straight onto cpOptions.
func bindCpFlags(fs *flag.FlagSet, o *cpOptions) {
	fs.BoolVar(&o.force, "f", false, "remove a destination that cannot be opened and try again")
	fs.BoolVar(&o.noClobber, "n", false, "do not overwrite an existing file")
	fs.BoolVar(&o.update, "u", false, "copy only when the source is newer")
	fs.BoolVar(&o.verbose, "v", false, "explain what is being done")
	fs.BoolVar(&o.deref, "L", false, "always follow symbolic links in sources")
	fs.BoolVar(&o.noDeref, "P", false, "never follow symbolic links in sources")
	fs.BoolVar(&o.hardLink, "l", false, "hard link files instead of copying")
	fs.BoolVar(&o.symLink, "s", false, "make symbolic links instead of copying")
	fs.BoolVar(&o.target.noTargetDir, "T", false, "treat DEST as a normal file")
	fs.StringVar(&o.target.targetDir, "t", "", "copy all sources into DIR")
	fs.StringVar(&o.target.targetDir, "target-directory", "", "same as -t")
}

// finishCpPreserve settles what is preserved from -p, -a and --preserve.
func finishCpPreserve(env *coreutils.Env, o cpOptions, list string, keepAll bool, operands []string) (cpOptions, []string, error) {
	if keepAll {
		o.preserve = preserveSet{mode: true, owner: true, times: true}
	}
	if list == "" {
		return o, operands, nil
	}
	p, err := parsePreserve(list, o.preserve)
	if err != nil {
		usageFail(env, "cp", "invalid argument "+coreutils.QuoteAlways(list)+" for '--preserve'")
		return o, nil, getopt.ErrUsage
	}
	o.preserve = p
	return o, operands, nil
}
