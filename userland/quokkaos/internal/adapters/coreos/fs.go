// Package coreos is the commands' ports (internal/coreutils FS and System)
// over the running kernel: os and syscall, nothing else.
package coreos

import (
	"io"
	"io/fs"
	"os"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// osFS is the real file system.
type osFS struct{}

// NewFS is the FS of the running kernel.
func NewFS() coreutils.FS { return osFS{} }

func (osFS) Open(name string) (io.ReadCloser, error) {
	return os.Open(name) // #nosec G304 -- the user's own operand, as any command opens it
}

func (osFS) OpenFile(name string, flag int, perm fs.FileMode) (io.ReadWriteCloser, error) {
	return os.OpenFile(name, flag, perm) // #nosec G304 -- the user's own operand, with the mode the command chose
}

func (osFS) Stat(name string) (fs.FileInfo, error)      { return os.Stat(name) }
func (osFS) Lstat(name string) (fs.FileInfo, error)     { return os.Lstat(name) }
func (osFS) ReadDir(name string) ([]fs.DirEntry, error) { return os.ReadDir(name) }
func (osFS) Mkdir(name string, perm fs.FileMode) error  { return os.Mkdir(name, perm) }
func (osFS) Remove(name string) error                   { return os.Remove(name) }
func (osFS) Rename(oldpath, newpath string) error       { return os.Rename(oldpath, newpath) }
func (osFS) Symlink(target, name string) error          { return os.Symlink(target, name) }
func (osFS) Link(oldpath, newpath string) error         { return os.Link(oldpath, newpath) }
func (osFS) Readlink(name string) (string, error)       { return os.Readlink(name) }
func (osFS) Chmod(name string, mode fs.FileMode) error  { return os.Chmod(name, mode) }
func (osFS) Chown(name string, uid, gid int) error      { return os.Chown(name, uid, gid) }
func (osFS) Lchown(name string, uid, gid int) error     { return os.Lchown(name, uid, gid) }
func (osFS) Getwd() (string, error)                     { return os.Getwd() }

func (osFS) Chtimes(name string, atime, mtime time.Time) error {
	return os.Chtimes(name, atime, mtime)
}

// Statfs is statfs(2) in bytes.
func (osFS) Statfs(path string) (coreutils.FSStats, error) {
	var s syscall.Statfs_t
	if err := syscall.Statfs(path, &s); err != nil {
		return coreutils.FSStats{}, &fs.PathError{Op: "statfs", Path: path, Err: err}
	}
	bs := uint64(s.Bsize) // #nosec G115 -- a block size is positive
	return coreutils.FSStats{Total: s.Blocks * bs, Free: s.Bfree * bs, Avail: s.Bavail * bs, Files: s.Files,
		FilesFree: s.Ffree, BlockSize: s.Bsize}, nil
}
