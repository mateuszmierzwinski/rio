package fileops

import (
	"context"
	"path"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	installUsage = "install [-cDv] [-m MODE] [-o OWNER] [-g GROUP] [-t DIR] SOURCE... DEST | install -d [-v] [-m MODE] DIR..."
	// installPerm is the mode install gives files and directories when -m
	// is not given.
	installPerm = 0o755
)

// installTool copies files into place and sets their mode and owner, as
// GNU install. An existing destination is removed first, so install never
// writes through a link it finds there.
type installTool struct{}

// installer installs one file or directory at a time.
type installer struct {
	ctx  context.Context
	env  *coreutils.Env
	o    installOptions
	mode fileMode
	own  ownerChange
}

// Run installs each operand.
func (installTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseInstall(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	in := installer{ctx: ctx, env: env, o: o, mode: fileMode{octal: true, value: installPerm}}
	if status := in.settle(); status != 0 {
		return status
	}
	if o.dirs {
		return in.installDirs(operands)
	}
	return in.installFiles(operands)
}

// parseInstall reads install's options; -c is accepted and has no effect,
// as in GNU.
func parseInstall(env *coreutils.Env, args []string) (installOptions, []string, error) {
	var o installOptions
	var compat bool
	fs := getopt.NewFlagSet("install", installUsage, env.Stderr)
	fs.BoolVar(&compat, "c", false, "ignored")
	fs.BoolVar(&o.dirs, "d", false, "treat all operands as directory names and make them")
	fs.BoolVar(&o.leading, "D", false, "make all leading directories of DEST")
	fs.BoolVar(&o.verbose, "v", false, "print the name of each file or directory")
	fs.StringVar(&o.mode, "m", "", "set the mode (default 0755)")
	fs.StringVar(&o.owner, "o", "", "set the owner")
	fs.StringVar(&o.group, "g", "", "set the group")
	fs.StringVar(&o.targetDir, "t", "", "copy all sources into DIR")
	operands, err := getopt.Parse(fs, args, "cdDv", "mogt")
	return o, operands, err
}

// settle parses -m, -o and -g.
func (in *installer) settle() int {
	if in.o.mode != "" {
		m, ok := optionalMode(in.env, "install", in.o.mode)
		if !ok {
			return 1
		}
		in.mode = *m
	}
	in.own = ownerChange{uid: -1, gid: -1}
	var err error
	if in.o.owner != "" {
		if in.own.uid, err = coreutils.LookupUID(in.env, in.o.owner); err != nil {
			return failPlain(in.env, "install", "invalid user "+coreutils.QuoteAlways(in.o.owner))
		}
	}
	if in.o.group != "" {
		if in.own.gid, err = coreutils.LookupGID(in.env, in.o.group); err != nil {
			return failPlain(in.env, "install", "invalid group "+coreutils.QuoteAlways(in.o.group))
		}
	}
	return 0
}

// installDirs is install -d: each operand made with its parents, then
// given the mode and owner.
func (in installer) installDirs(dirs []string) int {
	if len(dirs) == 0 {
		return usageFail(in.env, "install", "missing file operand")
	}
	status := 0
	for _, d := range dirs {
		if s := in.makeDirs(d); s != 0 {
			status |= s
			continue
		}
		status |= in.setAttributes(d, true)
	}
	return status
}

// makeDirs makes d and its parents, printing each under -v.
func (in installer) makeDirs(d string) int {
	created, failed, err := ensureDirs(in.env.FS, d)
	for _, c := range created {
		if in.o.verbose {
			say(in.env, "install: creating directory %s", coreutils.QuoteAlways(c))
		}
	}
	if err != nil {
		return fail(in.env, "install", "cannot create directory", failed, err)
	}
	return 0
}

// installFiles copies each source to its destination, making the leading
// directories first under -D.
func (in installer) installFiles(operands []string) int {
	if status := in.makeLeading(operands); status != 0 {
		return status
	}
	plan, ok := planTransfers(in.env, "install", operands, targetSpec{targetDir: in.o.targetDir})
	if !ok {
		return 1
	}
	status := 0
	for _, t := range plan {
		status |= in.installFile(t)
	}
	return status
}

// makeLeading is -D: the -t directory, or the destination's parent.
func (in installer) makeLeading(operands []string) int {
	switch {
	case !in.o.leading:
		return 0
	case in.o.targetDir != "":
		return in.makeDirs(in.o.targetDir)
	case len(operands) == 2:
		return in.makeDirs(path.Dir(operands[1]))
	}
	return 0
}

// installFile copies one file into place: an existing destination is
// removed first, then the copy gets the mode and owner.
func (in installer) installFile(t transfer) int {
	sfi, err := in.env.FS.Stat(t.src)
	if err != nil {
		return fail(in.env, "install", "cannot stat", t.src, err)
	}
	if sfi.IsDir() {
		return failPlain(in.env, "install", "omitting directory "+coreutils.QuoteAlways(t.src))
	}
	if isDirAt(in.env.FS, t.dst, true) {
		return failPlain(in.env, "install", "cannot overwrite directory "+coreutils.QuoteAlways(t.dst)+" with non-directory")
	}
	_ = in.env.FS.Remove(t.dst)
	c := copier{ctx: in.ctx, env: in.env, name: "install"}
	if status := c.writeCopy(t.src, t.dst, sfi); status != 0 {
		return status
	}
	if in.o.verbose {
		sayArrow(in.env, t.src, "->", t.dst)
	}
	return in.setAttributes(t.dst, false)
}

// setAttributes gives an installed path its mode and owner.
func (in installer) setAttributes(p string, isDir bool) int {
	if err := in.env.FS.Chmod(p, toFileMode(applyMode(in.mode, 0, isDir, 0))); err != nil {
		return fail(in.env, "install", "cannot change permissions of", p, err)
	}
	if in.own.uid < 0 && in.own.gid < 0 {
		return 0
	}
	if err := in.env.FS.Chown(p, in.own.uid, in.own.gid); err != nil {
		return fail(in.env, "install", "cannot change ownership of", p, err)
	}
	return 0
}
