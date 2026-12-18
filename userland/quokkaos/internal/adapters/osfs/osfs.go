// Package osfs is the filesystem adapter: the real implementations of the
// ports the pure packages are written against.
//
// It is the only place in QuokkaOS that touches `os` for files, which is
// what makes the gap report actionable — when a syscall is missing, there is
// one file to look in to see how the design works around it.
package osfs

import (
	"errors"
	"io"
	"io/fs"
	"os"
	"path"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/logfile"
)

// Files implements runlevel.Files.
type Files struct{}

// EmptyDir removes everything inside dir and keeps dir: what mounting a fresh
// tmpfs there would give. A missing dir is already empty. Links inside are
// removed, never followed. The root, an empty path and a relative path are
// refused — emptying the wrong tree is not recoverable.
func (Files) EmptyDir(dir string) error {
	if !emptiable(dir) {
		return errNotEmptiable
	}
	entries, err := os.ReadDir(dir)
	if errors.Is(err, fs.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	for _, e := range entries {
		if err := os.RemoveAll(path.Join(dir, e.Name())); err != nil {
			return err
		}
	}
	return nil
}

// emptiable is whether dir is a path EmptyDir may act on.
func emptiable(dir string) bool {
	clean := path.Clean(dir)
	return dir != "" && path.IsAbs(clean) && clean != "/"
}

// List is a directory's entries.
func (Files) List(dir string) ([]string, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	out := make([]string, 0, len(entries))
	for _, e := range entries {
		out = append(out, e.Name())
	}
	return out, nil
}

// ReadLink is a symlink's target.
func (Files) ReadLink(p string) (string, error) { return os.Readlink(p) }

// Exists follows symlinks, which is how a broken link is told from an
// absent one: os.Stat resolves, os.Lstat would not.
func (Files) Exists(p string) bool {
	_, err := os.Stat(p)
	return err == nil
}

// ReadFile is a file's contents.
func (Files) ReadFile(p string) ([]byte, error) { return os.ReadFile(p) }

// Store implements logfile.Store.
type Store struct{}

// Append opens for appending, creating the file and its directory.
//
// The directory is created because /var/log may not exist on a fresh
// install, and a service whose output cannot be captured must still start:
// losing the log is bad, refusing to boot over it is worse.
func (Store) Append(p string) (io.WriteCloser, error) {
	if err := os.MkdirAll(path.Dir(p), 0o755); err != nil {
		return nil, err
	}
	return os.OpenFile(p, os.O_WRONLY|os.O_CREATE|os.O_APPEND, 0o640)
}

// Size is a file's length, or zero when it is absent.
func (Store) Size(p string) int64 {
	info, err := os.Stat(p)
	if err != nil {
		return 0
	}
	return info.Size()
}

// Rename moves a file. This is the kernel's renameat2, implemented for
// exactly this: there is no ftruncate to bound a log with instead.
func (Store) Rename(from, to string) error { return os.Rename(from, to) }

// Remove deletes a file, ignoring its absence.
func (Store) Remove(p string) error {
	err := os.Remove(p)
	if os.IsNotExist(err) {
		return nil
	}
	return err
}

// Logs opens a service's capped log, implementing initd.Logs.
type Logs struct {
	Dir string
	Cap int64
}

// Open gives one service its log.
func (l Logs) Open(name string) (io.WriteCloser, error) {
	return logfile.New(Store{}, path.Join(l.Dir, name+".log"), l.Cap)
}

// MakeDir creates a directory, applying a mode and owner where asked.
//
// **The mode and the owner are reported as unsupported rather than
// silently skipped.** The kernel has no fchmodat or fchownat
// (docs/syscall-gaps.md), so `dirs = ["/run/httpd:0750:www"]` cannot be
// honoured in full; a caller that believed it had been would leave a
// world-readable directory where the service file asked for 0750. Returning
// the fact lets init log it once per directory.
func MakeDir(p string, mode uint32, hasMode bool, owner string) (unsupported []string, err error) {
	if err := os.MkdirAll(p, 0o755); err != nil {
		return nil, err
	}
	if hasMode {
		if err := os.Chmod(p, os.FileMode(mode)); err != nil {
			unsupported = append(unsupported, "mode")
		}
	}
	if owner != "" {
		unsupported = append(unsupported, "owner")
	}
	return unsupported, nil
}

// MTime is a file's modification time in nanoseconds, 0 when it is absent.
func (Files) MTime(p string) int64 {
	fi, err := os.Stat(p)
	if err != nil {
		return 0
	}
	return fi.ModTime().UnixNano()
}

// WriteFile replaces a file by writing a temporary one beside it and
// renaming it over, so a reader never sees half of it.
func (Files) WriteFile(p string, data []byte) error {
	if err := os.MkdirAll(path.Dir(p), 0o755); err != nil { // #nosec G301 -- /run/openrc, world-readable state
		return err
	}
	tmp := p + ".new"
	if err := os.WriteFile(tmp, data, 0o644); err != nil { // #nosec G306 -- a cache of public dependency data
		return err
	}
	return os.Rename(tmp, p)
}
