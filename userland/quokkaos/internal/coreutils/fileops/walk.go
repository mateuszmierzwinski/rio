package fileops

import (
	"io/fs"
)

// walk visits p (whose Lstat is fi) and, when it is a real directory,
// everything below it: each entry is Lstat'ed, so a symbolic link is
// visited as a link and never followed. Directories are visited before
// their entries, or after them when postOrder is set (rm). It returns 1 if
// any visit or directory read failed, and stops early when ctx ends.
func (w walkRun) walk(p string, fi fs.FileInfo) int {
	if w.ctx.Err() != nil {
		return failPlain(w.env, w.name, w.ctx.Err().Error())
	}
	status := 0
	if !w.postOrder {
		status |= w.visitor.visit(p, fi)
	}
	if fi.IsDir() {
		status |= w.walkEntries(p)
	}
	if w.postOrder {
		status |= w.visitor.visit(p, fi)
	}
	return status
}

// walkEntries walks each entry of directory dir.
func (w walkRun) walkEntries(dir string) int {
	entries, err := w.env.FS.ReadDir(dir)
	if err != nil {
		return fail(w.env, w.name, "cannot read directory", dir, err)
	}
	status := 0
	for _, e := range entries {
		child := joinPath(dir, e.Name())
		cfi, err := w.env.FS.Lstat(child)
		if err != nil {
			status |= fail(w.env, w.name, "cannot access", child, err)
			continue
		}
		status |= w.walk(child, cfi)
	}
	return status
}
