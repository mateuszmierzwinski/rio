package fileinfo

import (
	"io/fs"
	"path"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// maxLinkHops is how many links one canonicalisation follows before it
// calls the path a loop (ELOOP), as Linux's limit of 40.
const maxLinkHops = 40

// newResolver is a resolver over fsys.
func newResolver(fsys coreutils.FS, mode int, follow bool) resolver {
	return resolver{fs: fsys, mode: mode, follow: follow}
}

// canonicalize is p as an absolute path with no ".", ".." or (when
// following) links in it, walking it a component at a time through Lstat
// and Readlink. How much must exist is the resolver's mode; a link loop is
// ELOOP after maxLinkHops, never a hang.
func (rv resolver) canonicalize(p string) (string, error) {
	if p == "" {
		return "", syscall.ENOENT
	}
	w, err := rv.start(p)
	if err != nil {
		return "", err
	}
	for len(w.rest) > 0 {
		comp := w.rest[0]
		w.rest = w.rest[1:]
		if err := rv.step(&w, comp); err != nil {
			return "", err
		}
	}
	return w.resolved, nil
}

// start is the walk of p from the root: a relative p is taken from the
// working directory.
func (rv resolver) start(p string) (canonWalk, error) {
	if !strings.HasPrefix(p, "/") {
		wd, err := rv.fs.Getwd()
		if err != nil {
			return canonWalk{}, err
		}
		p = wd + "/" + p
	}
	return canonWalk{resolved: "/", rest: splitComponents(p)}, nil
}

// step resolves one component onto the walk.
func (rv resolver) step(w *canonWalk, comp string) error {
	switch comp {
	case ".":
		return nil
	case "..":
		w.resolved = path.Dir(w.resolved)
		return nil
	}
	next := joinPath(w.resolved, comp)
	info, err := rv.fs.Lstat(next)
	if err != nil {
		return rv.missing(w, next, err)
	}
	if rv.follow && info.Mode()&fs.ModeSymlink != 0 {
		return rv.expandLink(w, next)
	}
	if !info.IsDir() && info.Mode()&fs.ModeSymlink == 0 && len(w.rest) > 0 && rv.mode != canonMissing {
		return syscall.ENOTDIR
	}
	w.resolved = next
	return nil
}

// missing decides a component that is not there: an error unless the mode
// allows it (-m always, -f for the last component).
func (rv resolver) missing(w *canonWalk, next string, err error) error {
	allowed := rv.mode == canonMissing || (rv.mode == canonParents && len(w.rest) == 0)
	if !allowed || !isMissing(err) {
		return coreutils.CleanErr(err)
	}
	w.resolved = next
	return nil
}

// expandLink replaces the link at next with its target's components,
// counting the hop.
func (rv resolver) expandLink(w *canonWalk, next string) error {
	w.hops++
	if w.hops > maxLinkHops {
		return syscall.ELOOP
	}
	target, err := rv.fs.Readlink(next)
	if err != nil {
		return coreutils.CleanErr(err)
	}
	if strings.HasPrefix(target, "/") {
		w.resolved = "/"
	}
	w.rest = append(splitComponents(target), w.rest...)
	return nil
}
