package fileinfo

import (
	"context"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// mktemp's usage, no-value letters, default template and the most names
// it tries before giving up (each a fresh random draw).
const (
	mktempUsage     = "mktemp [-dqtu] [-p DIR] [--suffix=SUFF] [TEMPLATE]"
	mktempBools     = "dqtu"
	defaultTemplate = "tmp.XXXXXXXXXX"
	mktempAttempts  = 1000
	mktempFileMode  = 0o600
	mktempDirMode   = 0o700
)

// mktempTool creates a file (or with -d a directory) under a new,
// unpredictable name and prints it. The name's X's are replaced with
// characters from random (crypto/rand), and the file is created with
// O_EXCL, so an existing name — a link an attacker planted included — is
// never opened: another name is drawn instead.
type mktempTool struct {
	random io.Reader
}

// Run creates the file or directory and prints its name.
func (t mktempTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, template, err := parseMktempArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	full, err := mktempPath(env, o, template)
	if err != nil {
		return mktempFailOn(env, o, err, template)
	}
	tpl, err := parseTemplate(full, o.suffix, o.suffixSet)
	if err != nil {
		return mktempFailOn(env, o, err, full)
	}
	name, err := t.create(env, o, tpl)
	if err != nil {
		return mktempFail(env, o, fmt.Sprintf("failed to create %s via template %s: %s", mktempKind(o), coreutils.QuoteAlways(full), coreutils.ErrText(err)))
	}
	writeLine(env.Stdout, name, false)
	return 0
}

// parseMktempArgs reads mktemp's options and its one optional template.
func parseMktempArgs(env *coreutils.Env, args []string) (mktempOptions, string, error) {
	var o mktempOptions
	fs := getopt.NewFlagSet("mktemp", mktempUsage, env.Stderr)
	fs.BoolVar(&o.dir, "d", false, "create a directory")
	fs.BoolVar(&o.dir, "directory", false, "as -d")
	fs.BoolVar(&o.dryRun, "u", false, "only print a name (unsafe)")
	fs.BoolVar(&o.dryRun, "dry-run", false, "as -u")
	fs.BoolVar(&o.quiet, "q", false, "no message on failure")
	fs.BoolVar(&o.quiet, "quiet", false, "as -q")
	fs.BoolVar(&o.legacyT, "t", false, "the template is a name in $TMPDIR, -p's DIR or /tmp")
	fs.Var(optionalFlag{dst: &o.base, set: &o.baseSet}, "p", "the template is relative to DIR")
	fs.Var(optionalFlag{dst: &o.base, set: &o.baseSet}, "tmpdir", "as -p; bare, $TMPDIR or /tmp")
	fs.Var(optionalFlag{dst: &o.suffix, set: &o.suffixSet}, "suffix", "append SUFF after the X's")
	operands, err := getopt.Parse(fs, mktempArgs(getopt.ExpandShortFlags(args, mktempBools, "p")), mktempBools, "")
	if err != nil {
		return o, "", err
	}
	return checkMktempOperands(env, o, operands)
}

// mktempArgs turns -p DIR (clusters already split) into -p=DIR: -p is bound
// as an optional-value flag (for --tmpdir), which takes a value only after
// "=".
func mktempArgs(args []string) []string {
	out := make([]string, 0, len(args))
	for i := 0; i < len(args); i++ {
		switch {
		case args[i] == "--":
			return append(out, args[i:]...)
		case args[i] == "-p" && i+1 < len(args):
			out = append(out, "-p="+args[i+1])
			i++
		default:
			out = append(out, args[i])
		}
	}
	return out
}

// checkMktempOperands is the template: the default (which implies
// --tmpdir) when none is given, and at most one.
func checkMktempOperands(env *coreutils.Env, o mktempOptions, operands []string) (mktempOptions, string, error) {
	switch len(operands) {
	case 0:
		o.baseSet = true
		return o, defaultTemplate, nil
	case 1:
		return o, operands[0], nil
	}
	return o, "", extraOperand(env, "mktemp", operands[1])
}

// mktempPath is the template as a path: with -t in $TMPDIR, -p's DIR or
// /tmp (that order); with -p in DIR, $TMPDIR or /tmp; otherwise as given.
func mktempPath(env *coreutils.Env, o mktempOptions, template string) (string, error) {
	tmpdir := coreutils.Getenv(env, "TMPDIR")
	switch {
	case o.legacyT:
		if strings.ContainsRune(template, '/') {
			return "", errTemplateSlash
		}
		return joinPath(firstNonEmpty(tmpdir, o.base, "/tmp"), template), nil
	case o.baseSet:
		if strings.HasPrefix(template, "/") {
			return "", errTemplateAbsolute
		}
		return joinPath(firstNonEmpty(o.base, tmpdir, "/tmp"), template), nil
	}
	return template, nil
}

// firstNonEmpty is the first of ss that is not "".
func firstNonEmpty(ss ...string) string {
	for _, s := range ss {
		if s != "" {
			return s
		}
	}
	return ""
}

// create draws names until one can be made: each attempt that finds the
// name taken (EEXIST) draws again, up to mktempAttempts; any other error
// ends it.
func (t mktempTool) create(env *coreutils.Env, o mktempOptions, tpl mktempTemplate) (string, error) {
	var err error
	for i := 0; i < mktempAttempts; i++ {
		var chars string
		if chars, err = randomChars(t.random, tpl.xs); err != nil {
			return "", err
		}
		name := tpl.prefix + chars + tpl.suffix
		if err = makeTemp(env, o, name); !errors.Is(err, fs.ErrExist) {
			return name, coreutils.CleanErr(err)
		}
	}
	return "", coreutils.CleanErr(err)
}

// makeTemp makes name exclusively: a directory (0700), a file (0600,
// O_CREATE|O_EXCL) or, with -u, nothing, only checking the name is free.
func makeTemp(env *coreutils.Env, o mktempOptions, name string) error {
	switch {
	case o.dryRun:
		return dryRunCheck(env, name)
	case o.dir:
		return env.FS.Mkdir(name, mktempDirMode)
	}
	f, err := env.FS.OpenFile(name, os.O_RDWR|os.O_CREATE|os.O_EXCL, mktempFileMode)
	if err != nil {
		return err
	}
	return f.Close()
}

// dryRunCheck is fs.ErrExist when name is taken, nil when it is free.
func dryRunCheck(env *coreutils.Env, name string) error {
	if _, err := env.FS.Lstat(name); err == nil {
		return fs.ErrExist
	} else if !isMissing(err) {
		return err
	}
	return nil
}

// mktempKind is what mktemp was making, for its message.
func mktempKind(o mktempOptions) string {
	if o.dir {
		return "directory"
	}
	return "file"
}

// mktempFailOn is mktempFail for a template err refuses: "reason: 'template'".
func mktempFailOn(env *coreutils.Env, o mktempOptions, err error, template string) int {
	return mktempFail(env, o, err.Error()+": "+coreutils.QuoteAlways(template))
}

// mktempFail reports msg unless -q, and is status 1.
func mktempFail(env *coreutils.Env, o mktempOptions, msg string) int {
	if !o.quiet {
		_, _ = fmt.Fprintf(env.Stderr, "mktemp: %s\n", msg)
	}
	return 1
}
