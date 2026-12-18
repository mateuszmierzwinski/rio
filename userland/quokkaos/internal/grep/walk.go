package grep

import (
	"io/fs"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// searchAll searches each operand in turn; with none, standard input, or
// under -r the working directory. -m 0 reads nothing at all, as GNU's. Under
// -r every line is named, even from a single file operand, as GNU names it.
func (s *session) searchAll(operands []string) {
	s.showNames = s.o.names == namesShown || (s.o.names == namesAuto && (len(operands) > 1 || s.o.recurse != recurseNone))
	if s.o.maxCount == 0 {
		return
	}
	if len(operands) == 0 && s.o.recurse != recurseNone {
		s.searchWorkingDir()
		return
	}
	if len(operands) == 0 {
		operands = []string{coreutils.Stdin}
	}
	for _, op := range operands {
		if s.done {
			return
		}
		s.searchOperand(op)
	}
}

// searchWorkingDir is -r with no operand: ".", its files named without "./".
func (s *session) searchWorkingDir() {
	fi, err := s.env.FS.Stat(".")
	if err != nil {
		s.fileError(".", err)
		return
	}
	s.enterTree("", fi)
}

// searchOperand searches one command-line operand: standard input, a file,
// or under -r or -R a directory (a link to one is followed either way).
func (s *session) searchOperand(op string) {
	if op == coreutils.Stdin {
		s.searchReader(s.env.Stdin, s.stdinName())
		return
	}
	fi, err := s.env.FS.Stat(op)
	switch {
	case err != nil:
		s.fileError(op, err)
	case !fi.IsDir():
		s.searchFileUnlessSkipped(op)
	case s.o.recurse == recurseNone:
		s.fileError(op, syscall.EISDIR)
	case !anyGlobMatches(s.o.excludeDirs, op):
		s.enterTree(op, fi)
	}
}

// enterTree starts a recursive search at dir, whose files are then named.
func (s *session) enterTree(dir string, fi fs.FileInfo) {
	if s.o.names == namesAuto {
		s.showNames = true
	}
	s.walkDir(dir, fi)
}

// walkDir searches everything below dir. A directory already open above
// itself (a link loop under -R) is reported and not entered again.
func (s *session) walkDir(dir string, fi fs.FileInfo) {
	id, tracked := dirIDOf(fi)
	if tracked && s.ancestors[id] {
		s.warn(dir, errDirLoop)
		return
	}
	if tracked {
		s.ancestors[id] = true
		defer delete(s.ancestors, id)
	}
	entries, err := s.env.FS.ReadDir(fsName(dir))
	if err != nil {
		s.fileError(fsName(dir), err)
		return
	}
	for _, e := range entries {
		if s.done {
			return
		}
		s.visit(childPath(dir, e.Name()))
	}
}

// visit searches one entry found while recursing: -r skips symbolic
// links, -R follows them; directories are walked unless --exclude-dir'd.
func (s *session) visit(p string) {
	fi, err := s.entryInfo(p)
	switch {
	case err != nil:
		s.fileError(p, err)
	case fi.Mode()&fs.ModeSymlink != 0:
	case fi.IsDir():
		if !anyGlobMatches(s.o.excludeDirs, p) {
			s.walkDir(p, fi)
		}
	default:
		s.searchFileUnlessSkipped(p)
	}
}

// entryInfo is p's metadata as the recursion sees it: the link itself
// under -r, what it points to under -R.
func (s *session) entryInfo(p string) (fs.FileInfo, error) {
	if s.o.recurse == recurseLogical {
		return s.env.FS.Stat(p)
	}
	return s.env.FS.Lstat(p)
}

// searchFileUnlessSkipped searches the file p unless --exclude or --include
// leaves it out.
func (s *session) searchFileUnlessSkipped(p string) {
	if !s.skipsFile(p) {
		s.searchFile(p)
	}
}

// skipsFile is whether --exclude names p, or --include is given and does not.
func (s *session) skipsFile(p string) bool {
	return anyGlobMatches(s.o.excludes, p) || (len(s.o.includes) > 0 && !anyGlobMatches(s.o.includes, p))
}

// searchFile opens the file p and searches it.
func (s *session) searchFile(p string) {
	r, err := s.env.FS.Open(p)
	if err != nil {
		s.fileError(p, err)
		return
	}
	defer func() { _ = r.Close() }()
	s.searchReader(r, p)
}

// stdinName is how standard input is named in output: --label, or GNU's
// "(standard input)".
func (s *session) stdinName() string {
	if s.o.label != "" {
		return s.o.label
	}
	return "(standard input)"
}

// dirIDOf is a directory's device and inode; tracked is false when the
// file system gives none, so nothing is mistaken for a loop.
func dirIDOf(fi fs.FileInfo) (dirID, bool) {
	meta := coreutils.MetaOf(fi)
	return dirID{dev: meta.Dev, ino: meta.Ino}, meta.Ino != 0
}

// fileError reports a file grep could not read (unless -s) and marks the
// run as failed: status 2.
func (s *session) fileError(name string, err error) {
	s.failed = true
	s.warn(name, err)
}

// warn prints "grep: name: err" unless -s.
func (s *session) warn(name string, err error) {
	if s.o.noMessages {
		return
	}
	_ = s.out.Flush()
	_ = coreutils.ReportFile(s.env, "grep", name, coreutils.CleanErr(err))
}
