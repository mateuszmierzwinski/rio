package openrc

import (
	"errors"
	"fmt"
	"io"
	"io/fs"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// Errors checkpath reports.
var (
	errSymlink    = errors.New("is a symbolic link; refusing to touch it")
	errWrongType  = errors.New("exists and is not the kind asked for")
	errParentPerm = errors.New("its directory is not owned by root; refusing to change its mode or owner")
	errUsage      = errors.New("usage: checkpath -d|-D|-f|-F|-p|-W [-m mode] [-o owner[:group]] path…")
)

// checkpathOpts are one checkpath call's options.
type checkpathOpts struct {
	kind    byte // d D f F p W
	mode    fs.FileMode
	hasMode bool
	owner   string
	paths   []string
	quiet   bool
}

// checkpathCmd is checkpath: make sure a directory, file or fifo exists
// with a mode and owner — without ever following a symbolic link, and
// without changing what lies in a directory root does not own (OpenRC's
// CVE-2018-21269: a user who owns /run/foo could swap a file for a link to
// /etc/shadow between the check and the chown).
type checkpathCmd struct{ rc *rcContext }

func (checkpathCmd) Help() string { return errUsage.Error()[len("usage: "):] }

// Run applies the options to each path; status 1 if any failed.
func (c checkpathCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	o, err := parseCheckpath(args[1:])
	if err != nil {
		s.Errorf("checkpath: %v", err)
		return 1
	}
	status := 0
	for _, p := range o.paths {
		if err := c.check(o, p); err != nil {
			s.Errorf("checkpath: %s: %v", p, err)
			status = 1
		}
	}
	return status
}

// parseCheckpath reads checkpath's options.
func parseCheckpath(args []string) (checkpathOpts, error) {
	var o checkpathOpts
	for len(args) > 0 && len(args[0]) == 2 && args[0][0] == '-' {
		var err error
		if args, err = o.option(args); err != nil {
			return o, err
		}
	}
	o.paths = args
	if o.kind == 0 || len(o.paths) == 0 {
		return o, errUsage
	}
	return o, nil
}

// option consumes one option and returns the arguments after it.
func (o *checkpathOpts) option(args []string) ([]string, error) {
	switch c := args[0][1]; c {
	case 'd', 'D', 'f', 'F', 'p', 'W':
		o.kind = c
	case 'q':
		o.quiet = true
	case 'm', 'o':
		if len(args) < 2 {
			return nil, errUsage
		}
		return args[2:], o.value(c, args[1])
	default:
		return nil, errUsage
	}
	return args[1:], nil
}

// value stores -m's mode or -o's owner.
func (o *checkpathOpts) value(c byte, v string) error {
	if c == 'o' {
		o.owner = v
		return nil
	}
	m, err := strconv.ParseUint(v, 8, 32)
	if err != nil || m > 0o7777 {
		return fmt.Errorf("%q is not an octal mode", v)
	}
	o.mode, o.hasMode = fs.FileMode(m), true
	return nil
}

// check makes one path what was asked for.
func (c checkpathCmd) check(o checkpathOpts, p string) error {
	ops := c.rc.cfg.Paths
	if o.kind == 'W' {
		return boolErr(ops.Writable(p), "not writable")
	}
	fi, err := ops.Lstat(p)
	switch {
	case err == nil && fi.Mode()&fs.ModeSymlink != 0:
		return errSymlink
	case err == nil:
		if err := c.reuse(o, p, fi); err != nil {
			return err
		}
	default:
		if err := c.create(o, p); err != nil {
			return err
		}
	}
	return c.settle(o, p)
}

// reuse checks an existing path is of the right kind, emptying (-D) or
// truncating (-F) it when asked.
func (c checkpathCmd) reuse(o checkpathOpts, p string, fi fs.FileInfo) error {
	ops := c.rc.cfg.Paths
	switch o.kind {
	case 'd', 'D':
		if !fi.IsDir() {
			return errWrongType
		}
		if o.kind == 'D' {
			return ops.EmptyDir(p)
		}
	case 'f', 'F':
		if !fi.Mode().IsRegular() {
			return errWrongType
		}
		if o.kind == 'F' {
			return ops.CreateFile(p, fi.Mode().Perm(), true)
		}
	case 'p':
		if fi.Mode()&fs.ModeNamedPipe == 0 {
			return errWrongType
		}
	}
	return nil
}

// create makes the path: directories 0755, files 0644, unless -m says.
func (c checkpathCmd) create(o checkpathOpts, p string) error {
	ops := c.rc.cfg.Paths
	switch o.kind {
	case 'd', 'D':
		return ops.Mkdir(p, modeOr(o, 0o755))
	case 'p':
		return ops.Mkfifo(p, modeOr(o, 0o600))
	}
	return ops.CreateFile(p, modeOr(o, 0o644), false)
}

// settle applies -m and -o, refusing where the directory is not root's.
func (c checkpathCmd) settle(o checkpathOpts, p string) error {
	if !o.hasMode && o.owner == "" {
		return nil
	}
	ops := c.rc.cfg.Paths
	if uid, err := ops.ParentOwner(p); err != nil || uid != 0 && ops.Euid() == 0 {
		return errParentPerm
	}
	if o.hasMode {
		if err := ops.Chmod(p, o.mode); err != nil {
			return err
		}
	}
	if o.owner == "" {
		return nil
	}
	uid, gid, err := ops.Owner(o.owner)
	if err != nil {
		return err
	}
	return ops.Chown(p, uid, gid)
}

// modeOr is -m's mode, or the default.
func modeOr(o checkpathOpts, def fs.FileMode) fs.FileMode {
	if o.hasMode {
		return o.mode
	}
	return def
}

// boolErr is nil when ok, otherwise an error saying why.
func boolErr(ok bool, why string) error {
	if ok {
		return nil
	}
	return errors.New(why)
}
