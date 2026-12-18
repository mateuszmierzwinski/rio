package fileops

import (
	"errors"
	"io/fs"
	"path"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// maxLinkHops is how many symbolic links canonical follows, as the
// kernel's own limit (MAXSYMLINKS).
const maxLinkHops = 40

// absPath is p made absolute against the working directory and cleaned.
func absPath(fsys coreutils.FS, p string) string {
	if strings.HasPrefix(p, "/") {
		return path.Clean(p)
	}
	wd, err := fsys.Getwd()
	if err != nil {
		wd = "/"
	}
	return path.Join(wd, p)
}

// canonical is p absolute with every symbolic link in it followed, as
// realpath -m: components that do not exist are kept as written. It is
// what "into itself" checks compare, so a link cannot hide that a target
// lies inside a source.
func canonical(fsys coreutils.FS, p string) string {
	todo := splitAbs(absPath(fsys, p))
	done, hops := "/", 0
	for len(todo) > 0 {
		c := todo[0]
		todo = todo[1:]
		next := path.Join(done, c)
		target, ok := linkAt(fsys, next)
		if c == ".." || !ok || hops >= maxLinkHops {
			done = next
			continue
		}
		hops++
		todo = append(linkParts(target), todo...)
		if strings.HasPrefix(target, "/") {
			done = "/"
		}
	}
	return done
}

// linkParts is a link target's components, "." and empty ones dropped and
// ".." kept for canonical to apply.
func linkParts(target string) []string {
	var out []string
	for _, c := range strings.Split(target, "/") {
		if c != "" && c != "." {
			out = append(out, c)
		}
	}
	return out
}

// linkAt is the target of the symbolic link at p, if p is one.
func linkAt(fsys coreutils.FS, p string) (string, bool) {
	fi, err := fsys.Lstat(p)
	if err != nil || fi.Mode()&fs.ModeSymlink == 0 {
		return "", false
	}
	target, err := fsys.Readlink(p)
	return target, err == nil
}

// exists is whether anything, a dangling link included, is at p.
func exists(fsys coreutils.FS, p string) bool {
	_, err := fsys.Lstat(p)
	return err == nil
}

// isDirAt is whether p is a directory, following a link at p unless
// noDeref is set.
func isDirAt(fsys coreutils.FS, p string, noDeref bool) bool {
	stat := fsys.Stat
	if noDeref {
		stat = fsys.Lstat
	}
	fi, err := stat(p)
	return err == nil && fi.IsDir()
}

// isSymlink is whether fi is a symbolic link.
func isSymlink(fi fs.FileInfo) bool { return fi.Mode()&fs.ModeSymlink != 0 }

// sameFile is whether two infos are the same file (inode and device).
func sameFile(a, b fs.FileInfo) bool {
	ma, mb := coreutils.MetaOf(a), coreutils.MetaOf(b)
	return ma.Ino != 0 && ma.Ino == mb.Ino && ma.Dev == mb.Dev
}

// isNotExist is whether err says the path is missing.
func isNotExist(err error) bool {
	return errors.Is(err, fs.ErrNotExist) || errors.Is(err, syscall.ENOENT)
}
