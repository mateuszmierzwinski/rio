package store

import (
	"os"
	"path/filepath"
)

// writeAtomic replaces path with data: written to a temporary file in the
// same directory (so the rename cannot cross filesystems), synced, renamed
// over path, and the directory synced so the rename itself is durable.
func writeAtomic(path string, data []byte) error {
	dir := filepath.Dir(path)
	tmp, err := os.CreateTemp(dir, ".tmp-*")
	if err != nil {
		return ErrWrite
	}
	name := tmp.Name()
	if err := fillAndClose(tmp, data); err != nil {
		_ = os.Remove(name)
		return err
	}
	if err := os.Rename(name, path); err != nil {
		_ = os.Remove(name)
		return ErrWrite
	}
	return syncDir(dir)
}

// fillAndClose writes data to f, tightens its mode, syncs and closes it.
func fillAndClose(f *os.File, data []byte) error {
	_, werr := f.Write(data)
	cerr := f.Chmod(fileMode)
	serr := f.Sync()
	clerr := f.Close()
	if werr != nil || cerr != nil || serr != nil || clerr != nil {
		return ErrWrite
	}
	return nil
}

// syncDir makes a rename in dir durable.
func syncDir(dir string) error {
	d, err := os.Open(dir) // #nosec G304 -- a directory in the operator's -state directory, opened only to fsync it
	if err != nil {
		return ErrWrite
	}
	defer func() { _ = d.Close() }()
	if err := d.Sync(); err != nil {
		return ErrWrite
	}
	return nil
}
