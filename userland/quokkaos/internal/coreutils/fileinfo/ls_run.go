package fileinfo

import (
	"context"
	"io"
	"io/fs"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// newLsRun is a run of ls with options o.
func newLsRun(ctx context.Context, env *coreutils.Env, o lsOptions) *lsRun {
	return &lsRun{ctx: ctx, env: env, o: o, now: env.Sys.Now(), names: newIDNames(env), active: map[fileID]bool{}}
}

// run lists the operands: the files among them as one listing, then each
// directory under its name when there is more than one operand or -R.
func (r *lsRun) run(operands []string) int {
	if len(operands) == 0 {
		operands = []string{"."}
	}
	files, dirs := r.operandEntries(operands)
	r.sortEntries(files)
	r.sortEntries(dirs)
	if len(files) > 0 {
		r.writeListing(files, false)
		r.printed = true
	}
	headers := len(operands) > 1 || r.o.recursive
	for i := range dirs {
		r.listDir(&dirs[i], headers, 2)
	}
	return r.status
}

// operandEntries looks up each operand, reporting the missing ones (status
// 2, as GNU), and splits them into what is listed itself and the
// directories whose contents are.
func (r *lsRun) operandEntries(operands []string) ([]lsEntry, []lsEntry) {
	var files, dirs []lsEntry
	for _, op := range operands {
		e, err := r.entryFor(op, op, r.o.derefCmdline)
		if err != nil {
			r.fail(op, err, 2)
			continue
		}
		if e.info.IsDir() && !r.o.dirsAsFiles {
			dirs = append(dirs, e)
		} else {
			files = append(files, e)
		}
	}
	return files, dirs
}

// fail reports a path ls could not list and raises the status to at least
// status.
func (r *lsRun) fail(p string, err error, status int) {
	coreutils.ReportFile(r.env, "ls", displayName(p, r.o.quoting), coreutils.CleanErr(err))
	r.status = max(r.status, status)
}

// entryFor is the entry for path p shown as name; a link's target is read,
// and with follow the entry describes what the link points to (unless it
// dangles, when the link itself is shown).
func (r *lsRun) entryFor(name, p string, follow bool) (lsEntry, error) {
	info, err := r.env.FS.Lstat(p)
	if err != nil {
		return lsEntry{}, err
	}
	e := lsEntry{name: name, path: p, info: info}
	if info.Mode()&fs.ModeSymlink != 0 {
		r.readLink(&e, follow)
	}
	e.meta = coreutils.MetaOf(e.info)
	return e, nil
}

// readLink fills in a link entry's target and what it points to.
func (r *lsRun) readLink(e *lsEntry, follow bool) {
	e.target, _ = r.env.FS.Readlink(e.path)
	ti, err := r.env.FS.Stat(e.path)
	if err != nil {
		return
	}
	e.targetInfo = ti
	if follow {
		e.info = ti
	}
}

// listDir lists one directory's contents, then with -R its subdirectories
// in order. A directory already being listed (a link loop under -L) is
// refused, so a loop ends rather than recursing for ever; failStatus is
// the status a directory that cannot be read gives.
func (r *lsRun) listDir(dir *lsEntry, header bool, failStatus int) {
	if r.ctx.Err() != nil {
		return
	}
	id := fileID{dev: dir.meta.Dev, ino: dir.meta.Ino}
	if r.active[id] {
		r.fail(dir.path, errAlreadyListed, 1)
		return
	}
	entries, err := r.readEntries(dir.path)
	if err != nil {
		r.fail(dir.path, err, failStatus)
		return
	}
	r.active[id] = true
	defer delete(r.active, id)
	r.startSection(dir.path, header)
	r.sortEntries(entries)
	r.writeListing(entries, true)
	r.recurse(entries)
}

// recurse lists, with -R, each subdirectory among entries.
func (r *lsRun) recurse(entries []lsEntry) {
	if !r.o.recursive {
		return
	}
	for i := range entries {
		if isSubdir(&entries[i]) {
			r.listDir(&entries[i], true, 1)
		}
	}
}

// isSubdir is whether -R descends into e: a directory other than . and ..
func isSubdir(e *lsEntry) bool {
	return e.info.IsDir() && e.name != "." && e.name != ".."
}

// startSection begins a directory's listing: a blank line after what came
// before, and its name as a heading when asked.
func (r *lsRun) startSection(p string, header bool) {
	var b strings.Builder
	if r.printed {
		b.WriteByte('\n')
	}
	if header {
		b.WriteString(displayName(p, r.o.quoting) + ":\n")
	}
	r.printed = true
	_, _ = io.WriteString(r.env.Stdout, b.String())
}

// readEntries is a directory's entries that are shown: . and .. with -a,
// the dot files with -a or -A, and the rest.
func (r *lsRun) readEntries(dir string) ([]lsEntry, error) {
	des, err := r.env.FS.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	entries := r.dotEntries(dir)
	for _, de := range des {
		if !r.shown(de.Name()) {
			continue
		}
		p := joinPath(dir, de.Name())
		e, err := r.entryFor(de.Name(), p, r.o.derefAll)
		if err != nil {
			r.fail(p, err, 1)
			continue
		}
		entries = append(entries, e)
	}
	return entries, nil
}

// dotEntries is . and .. of dir, with -a.
func (r *lsRun) dotEntries(dir string) []lsEntry {
	if r.o.show != showAll {
		return nil
	}
	var out []lsEntry
	for _, n := range []string{".", ".."} {
		if e, err := r.entryFor(n, joinPath(dir, n), false); err == nil {
			out = append(out, e)
		}
	}
	return out
}

// shown is whether a directory entry is listed: a dot file only with -a
// or -A.
func (r *lsRun) shown(name string) bool {
	if name == "." || name == ".." {
		return false
	}
	return r.o.show != showVisible || !strings.HasPrefix(name, ".")
}

// newIDNames is an empty cache of owner names.
func newIDNames(env *coreutils.Env) *idNames {
	return &idNames{env: env, users: map[int]string{}, groups: map[int]string{}}
}

// user is uid's name (or number), looked up once.
func (n *idNames) user(uid int) string { return n.cached(n.users, uid, coreutils.UserName) }

// group is gid's name (or number), looked up once.
func (n *idNames) group(gid int) string { return n.cached(n.groups, gid, coreutils.GroupName) }

// cached is id's name from cache, looked up with lookup the first time.
func (n *idNames) cached(cache map[int]string, id int, lookup func(*coreutils.Env, int) string) string {
	if s, ok := cache[id]; ok {
		return s
	}
	s := lookup(n.env, id)
	cache[id] = s
	return s
}
