// Package fsadapter is the Store over a host directory, through os.Root so
// that no path (`..`, an absolute one, a symlink) can reach outside it.
package fsadapter

import (
	"errors"
	"io"
	"io/fs"
	"os"
	"sort"
	"syscall"
)

// Dir is a directory exported read-write.
type Dir struct {
	root *os.Root
}

// Open roots the store at dir.
func Open(dir string) (*Dir, error) {
	r, err := os.OpenRoot(dir)
	if err != nil {
		return nil, err
	}
	return &Dir{root: r}, nil
}

// Close releases the root.
func (d *Dir) Close() error {
	return d.root.Close()
}

// Stat describes path, following a final symlink only within the root.
func (d *Dir) Stat(path string) (fs.FileInfo, error) {
	return d.root.Stat(path)
}

// regular refuses anything but a regular file before it is opened: opening
// a FIFO would block the connection for ever, and a device is not data.
// A path that does not exist yet passes (WRITE creates it). A symbolic link
// is judged by what it names — followed only inside the root, as every
// os.Root operation is — so a file reached through a link still reads.
func (d *Dir) regular(path string) error {
	fi, err := d.root.Stat(path)
	switch {
	case errors.Is(err, fs.ErrNotExist):
		return nil
	case err != nil:
		return err
	case fi.IsDir():
		return syscall.EISDIR
	case !fi.Mode().IsRegular():
		return syscall.EINVAL
	}
	return nil
}

// ReadAt reads up to n bytes at off; a short read at the end is not an error.
func (d *Dir) ReadAt(path string, off int64, n int) ([]byte, error) {
	if err := d.regular(path); err != nil {
		return nil, err
	}
	f, err := d.root.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	b := make([]byte, n)
	got, err := f.ReadAt(b, off)
	if err != nil && !errors.Is(err, io.EOF) {
		return nil, err
	}
	return b[:got], nil
}

// List returns a directory's entries sorted by name, so an index into it
// is stable between two LIST calls.
func (d *Dir) List(path string) ([]fs.DirEntry, error) {
	f, err := d.root.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	entries, err := f.ReadDir(-1)
	if err != nil {
		return nil, err
	}
	sort.Slice(entries, func(i, j int) bool { return entries[i].Name() < entries[j].Name() })
	return entries, nil
}

// WriteAt writes data at off, creating the file (0644) if needed.
func (d *Dir) WriteAt(path string, off int64, data []byte) (int, error) {
	if err := d.regular(path); err != nil {
		return 0, err
	}
	f, err := d.root.OpenFile(path, os.O_WRONLY|os.O_CREATE, 0o644)
	if err != nil {
		return 0, err
	}
	defer f.Close()
	return f.WriteAt(data, off)
}

// MkdirAll creates path and its parents (0755).
func (d *Dir) MkdirAll(path string) error {
	return d.root.MkdirAll(path, 0o755)
}

// Remove removes a file or an empty directory.
func (d *Dir) Remove(path string) error {
	return d.root.Remove(path)
}

// Truncate sets a file's size.
func (d *Dir) Truncate(path string, size int64) error {
	if err := d.regular(path); err != nil {
		return err
	}
	f, err := d.root.OpenFile(path, os.O_WRONLY, 0)
	if err != nil {
		return err
	}
	defer f.Close()
	return f.Truncate(size)
}

// Readlink is a symbolic link's target, as stored: it is the client's to
// resolve, and following it here could name something outside the root.
func (d *Dir) Readlink(path string) (string, error) {
	return d.root.Readlink(path)
}

// Chmod sets a file's permission bits. A final symlink is followed only
// inside the root, as every os.Root operation is.
func (d *Dir) Chmod(path string, mode fs.FileMode) error {
	return d.root.Chmod(path, mode)
}

// Rename moves from to to, both inside the root.
func (d *Dir) Rename(from, to string) error {
	return d.root.Rename(from, to)
}
