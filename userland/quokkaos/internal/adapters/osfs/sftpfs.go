package osfs

import (
	"io/fs"
	"os"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/sftp"
)

// SFTPFiles is the SFTP server's FileSystem port on the machine's own files.
type SFTPFiles struct{}

// OpenFile opens a file for the session (os.OpenFile).
func (SFTPFiles) OpenFile(p string, flag int, perm fs.FileMode) (sftp.File, error) {
	f, err := os.OpenFile(p, flag, perm) // #nosec G304 -- the logged-in administrator's own request
	if err != nil {
		return nil, err
	}
	return f, nil
}

// Stat follows links.
func (SFTPFiles) Stat(p string) (fs.FileInfo, error) { return os.Stat(p) }

// Lstat does not.
func (SFTPFiles) Lstat(p string) (fs.FileInfo, error) { return os.Lstat(p) }

// ReadDir lists a directory with each entry's information.
func (SFTPFiles) ReadDir(p string) ([]fs.FileInfo, error) {
	entries, err := os.ReadDir(p)
	if err != nil {
		return nil, err
	}
	out := make([]fs.FileInfo, 0, len(entries))
	for _, e := range entries {
		if fi, err := e.Info(); err == nil {
			out = append(out, fi)
		}
	}
	return out, nil
}

// Mkdir makes one directory.
func (SFTPFiles) Mkdir(p string, perm fs.FileMode) error { return os.Mkdir(p, perm) }

// Remove removes a file or an empty directory.
func (SFTPFiles) Remove(p string) error { return os.Remove(p) }

// Rename renames, replacing an existing target (renameat2).
func (SFTPFiles) Rename(from, to string) error { return os.Rename(from, to) }

// Chmod changes permissions.
func (SFTPFiles) Chmod(p string, mode fs.FileMode) error { return os.Chmod(p, mode) }

// Chtimes changes the access and modification times.
func (SFTPFiles) Chtimes(p string, atime, mtime time.Time) error { return os.Chtimes(p, atime, mtime) }

// Truncate sets a file's size.
func (SFTPFiles) Truncate(p string, size int64) error { return os.Truncate(p, size) }

// Readlink reads a symbolic link.
func (SFTPFiles) Readlink(p string) (string, error) { return os.Readlink(p) }

// Symlink makes a symbolic link at link pointing to target.
func (SFTPFiles) Symlink(target, link string) error { return os.Symlink(target, link) }
