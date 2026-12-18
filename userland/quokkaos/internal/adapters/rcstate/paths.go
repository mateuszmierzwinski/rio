package rcstate

import (
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
)

// errNoOwner is a directory whose owner cannot be read.
var errNoOwner = errors.New("cannot read the directory's owner")

// Paths implements openrc.PathOps on the real file system.
type Paths struct{}

// Lstat is os.Lstat.
func (Paths) Lstat(p string) (fs.FileInfo, error) { return os.Lstat(p) }

// ParentOwner is the uid owning the directory p is in.
func (Paths) ParentOwner(p string) (int, error) {
	fi, err := os.Lstat(filepath.Dir(p))
	if err != nil {
		return 0, err
	}
	st, ok := fi.Sys().(*syscall.Stat_t)
	if !ok {
		return 0, errNoOwner
	}
	return int(st.Uid), nil
}

// Mkdir makes a directory and gives it the mode exactly (not less the umask).
func (Paths) Mkdir(p string, mode fs.FileMode) error {
	if err := os.Mkdir(p, mode); err != nil {
		return err
	}
	return os.Chmod(p, mode)
}

// CreateFile creates a file that must not exist yet, or truncates an
// existing regular one; either way never through a link.
func (Paths) CreateFile(p string, mode fs.FileMode, truncate bool) error {
	flag := os.O_WRONLY | os.O_CREATE | syscall.O_NOFOLLOW | os.O_EXCL
	if truncate {
		flag = os.O_WRONLY | os.O_TRUNC | syscall.O_NOFOLLOW
	}
	f, err := os.OpenFile(p, flag, mode) // #nosec G304 -- the path a service script asks checkpath for
	if err != nil {
		return err
	}
	return f.Close()
}

// Mkfifo makes a named pipe.
func (Paths) Mkfifo(p string, mode fs.FileMode) error { return syscall.Mkfifo(p, uint32(mode.Perm())) }

// EmptyDir removes what a directory holds; links inside are removed, not followed.
func (Paths) EmptyDir(p string) error {
	entries, err := os.ReadDir(p)
	if err != nil {
		return err
	}
	for _, e := range entries {
		if err := os.RemoveAll(filepath.Join(p, e.Name())); err != nil {
			return err
		}
	}
	return nil
}

// Chmod is os.Chmod (the caller has checked the path is not a link).
func (Paths) Chmod(p string, mode fs.FileMode) error { return os.Chmod(p, mode) }

// Chown is os.Chown (the caller has checked the path is not a link).
func (Paths) Chown(p string, uid, gid int) error { return os.Chown(p, uid, gid) }

// Owner resolves user[:group].
func (Paths) Owner(spec string) (int, int, error) {
	cred, err := proc.Credential(spec)
	if err != nil {
		return 0, 0, err
	}
	return int(cred.Uid), int(cred.Gid), nil
}

// Writable reports whether this process may write the path.
func (Paths) Writable(p string) bool { return shellos.FS{}.Access(p, 2) }

// Euid is this process's effective uid.
func (Paths) Euid() int { return os.Geteuid() }
