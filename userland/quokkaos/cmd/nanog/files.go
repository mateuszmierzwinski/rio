package main

import (
	"errors"
	"io/fs"
	"os"
)

// newFileMode is a new file's permission bits, before the umask.
const newFileMode = 0o644

// osFiles is nanog's Files over the filesystem.
type osFiles struct{}

func (osFiles) Read(path string) ([]byte, error) {
	return os.ReadFile(path) // #nosec G304 -- the file the user asked to edit
}

// Write replaces the file in place, so its permissions, owner and other
// links stay as they were, as nano does.
func (osFiles) Write(path string, data []byte) error {
	mode := fs.FileMode(newFileMode)
	if info, err := os.Stat(path); err == nil {
		mode = info.Mode().Perm()
	} else if !errors.Is(err, fs.ErrNotExist) {
		return err
	}
	return os.WriteFile(path, data, mode) // #nosec G306 -- an existing file keeps its mode; a new one is 0644 as nano makes it
}
