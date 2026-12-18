package fileops

import (
	"context"
	"errors"
	"path"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	mkdirUsage = "mkdir [-pv] [-m MODE] DIRECTORY..."
	rmdirUsage = "rmdir [-pv] [--ignore-fail-on-non-empty] DIRECTORY..."
	// newDirPerm is the mode a directory is asked for; the kernel's umask
	// takes its share.
	newDirPerm = 0o777
)

// mkdirTool makes directories, as GNU mkdir.
type mkdirTool struct{}

// rmdirTool removes empty directories, as GNU rmdir.
type rmdirTool struct{}

// Run makes each operand.
func (mkdirTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	var o mkdirOptions
	fs := getopt.NewFlagSet("mkdir", mkdirUsage, env.Stderr)
	fs.BoolVar(&o.parents, "p", false, "make parents as needed; no error if existing")
	fs.BoolVar(&o.parents, "parents", false, "same as -p")
	fs.BoolVar(&o.verbose, "v", false, "print a message for each created directory")
	fs.StringVar(&o.mode, "m", "", "set the mode, as in chmod")
	fs.StringVar(&o.mode, "mode", "", "same as -m")
	operands, err := getopt.Parse(fs, args, "pv", "m")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	mode, ok := optionalMode(env, "mkdir", o.mode)
	if !ok {
		return 1
	}
	if len(operands) == 0 {
		return usageFail(env, "mkdir", "missing operand")
	}
	status := 0
	for _, p := range operands {
		status |= makeDirectory(env, o, mode, p)
	}
	return status
}

// optionalMode parses a -m mode when one was given; nil when none.
func optionalMode(env *coreutils.Env, name, text string) (*fileMode, bool) {
	if text == "" {
		return nil, true
	}
	m, err := parseMode(text)
	if err != nil {
		failPlain(env, name, "invalid mode "+coreutils.QuoteAlways(text))
		return nil, false
	}
	return &m, true
}

// makeDirectory makes one operand (with its parents under -p), then
// gives it the -m mode.
func makeDirectory(env *coreutils.Env, o mkdirOptions, mode *fileMode, p string) int {
	var created []string
	var err error
	failed := p
	if o.parents {
		created, failed, err = ensureDirs(env.FS, p)
	} else if err = env.FS.Mkdir(p, newDirPerm); err == nil {
		created = []string{p}
	}
	for _, d := range created {
		if o.verbose {
			say(env, "mkdir: created directory %s", coreutils.QuoteAlways(d))
		}
	}
	if err != nil {
		return fail(env, "mkdir", "cannot create directory", failed, err)
	}
	if mode != nil && len(created) > 0 && created[len(created)-1] == p {
		return setDirMode(env, "mkdir", p, *mode, newDirPerm&^defaultUmask, defaultUmask)
	}
	return 0
}

// setDirMode gives a new directory mode m, applied to base.
func setDirMode(env *coreutils.Env, name, p string, m fileMode, base, umask uint32) int {
	if err := env.FS.Chmod(p, toFileMode(applyMode(m, base, true, umask))); err != nil {
		return fail(env, name, "cannot set permissions of", p, err)
	}
	return 0
}

// ensureDirs makes p and every missing directory above it, as mkdir -p;
// it returns those it made, in order, and on failure the path that failed.
func ensureDirs(fsys coreutils.FS, p string) ([]string, string, error) {
	var created []string
	for _, prefix := range pathPrefixes(p) {
		if isDirAt(fsys, prefix, false) {
			continue
		}
		if err := fsys.Mkdir(prefix, newDirPerm); err != nil {
			return created, prefix, err
		}
		created = append(created, prefix)
	}
	return created, "", nil
}

// Run removes each operand, and its parents under -p.
func (rmdirTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	var o rmdirOptions
	fs := getopt.NewFlagSet("rmdir", rmdirUsage, env.Stderr)
	fs.BoolVar(&o.parents, "p", false, "remove DIRECTORY and its ancestors")
	fs.BoolVar(&o.parents, "parents", false, "same as -p")
	fs.BoolVar(&o.verbose, "v", false, "print a message for each removed directory")
	fs.BoolVar(&o.ignoreNonEmpty, "ignore-fail-on-non-empty", false, "ignore a directory that is not empty")
	operands, err := getopt.Parse(fs, args, "pv", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) == 0 {
		return usageFail(env, "rmdir", "missing operand")
	}
	status := 0
	for _, p := range operands {
		status |= removeDirChain(env, o, p)
	}
	return status
}

// removeDirChain removes p and, under -p, each parent named in it, until
// one cannot be removed.
func removeDirChain(env *coreutils.Env, o rmdirOptions, p string) int {
	for {
		status, removed := removeDir(env, o, p)
		parent := path.Dir(strings.TrimRight(p, "/"))
		if !removed || !o.parents || parent == "." || parent == "/" || parent == p {
			return status
		}
		p = parent
	}
}

// removeDir removes one empty directory; removed reports whether it went.
func removeDir(env *coreutils.Env, o rmdirOptions, p string) (int, bool) {
	if o.verbose {
		say(env, "rmdir: removing directory, %s", coreutils.QuoteAlways(p))
	}
	fi, err := env.FS.Lstat(p)
	if err == nil && !fi.IsDir() {
		err = syscall.ENOTDIR
	}
	if err == nil {
		err = env.FS.Remove(p)
	}
	if err == nil {
		return 0, true
	}
	if o.ignoreNonEmpty && (errors.Is(err, syscall.ENOTEMPTY) || errors.Is(err, syscall.EEXIST)) {
		return 0, false
	}
	return fail(env, "rmdir", "failed to remove", p, err), false
}
