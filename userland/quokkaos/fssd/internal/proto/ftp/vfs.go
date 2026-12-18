package ftp

import (
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// The virtual namespace: "/" holds the shares the caller may use over FTP,
// "/<share>/<name>" is name inside that share's Tree. A Tree is asked for
// on every command, so a permission changed in the panel applies at once.

// resolve is a client's path argument as a target, relative to the CWD.
func (s *session) resolve(arg string) target {
	return splitVirtual(resolveVirtual(s.cwd, arg))
}

// openTree is one share as this caller may use it over FTP.
func (s *session) openTree(share string) (fsys.Tree, error) {
	return s.dir.Open(s.ctx, s.who, shares.FTP, share)
}

// inShare resolves arg to something inside a share and opens that share.
// The virtual root holds no files, so it is refused (550) like an error
// from opening the share; the reply is sent and ok is false then.
func (s *session) inShare(arg string) (fsys.Tree, target, bool) {
	t := s.resolve(arg)
	if t.share == "" {
		s.replyError(errVirtualRoot)
		return nil, t, false
	}
	tree, err := s.openTree(t.share)
	if err != nil {
		s.replyError(err)
		return nil, t, false
	}
	return tree, t, true
}

// statTarget describes what a target names, the virtual root included.
func (s *session) statTarget(t target) (entry, error) {
	if t.share == "" {
		return entry{info: fsys.Info{Name: "/", Dir: true}, perm: fsys.PermRead, fixed: true}, nil
	}
	tree, err := s.openTree(t.share)
	if err != nil {
		return entry{}, err
	}
	info, err := tree.Stat(t.name)
	if err != nil {
		return entry{}, err
	}
	return entry{info: info, perm: tree.Perm(), fixed: t.name == ""}, nil
}

// checkDir answers nil when a target is a directory one may enter.
func (s *session) checkDir(t target) error {
	e, err := s.statTarget(t)
	if err != nil {
		return err
	}
	if !e.info.Dir {
		return fsys.ErrNotDir
	}
	return nil
}

// listEntries is what a listing of t shows: the shares at the root, a
// directory's entries, or — when allowFile — a file as its own one entry.
func (s *session) listEntries(t target, allowFile bool) ([]entry, error) {
	if t.share == "" {
		return s.shareEntries()
	}
	tree, err := s.openTree(t.share)
	if err != nil {
		return nil, err
	}
	info, err := tree.Stat(t.name)
	if err != nil {
		return nil, err
	}
	if !info.Dir && !allowFile {
		return nil, fsys.ErrNotDir
	}
	if !info.Dir {
		return []entry{{info: info, perm: tree.Perm()}}, nil
	}
	return dirEntries(tree, t.name)
}

// dirEntries is a directory's listing with the share's permission.
func dirEntries(tree fsys.Tree, name string) ([]entry, error) {
	infos, err := tree.List(name)
	if err != nil {
		return nil, err
	}
	out := make([]entry, 0, len(infos))
	for _, i := range infos {
		out = append(out, entry{info: i, perm: tree.Perm()})
	}
	return out, nil
}

// shareEntries is the virtual root's listing: one directory per share the
// caller may use over FTP, dated by the share's own directory. A share that
// cannot be opened just now is left out.
func (s *session) shareEntries() ([]entry, error) {
	views, err := s.dir.Shares(s.ctx, s.who, shares.FTP)
	if err != nil {
		return nil, err
	}
	out := make([]entry, 0, len(views))
	for _, v := range views {
		e, err := s.statTarget(target{path: "/" + v.Name, share: v.Name})
		if err != nil {
			continue
		}
		e.info.Name = v.Name
		out = append(out, e)
	}
	return out, nil
}
