// Package reserved cleans a share's reserved area (<share>/.fssd/stage and
// <share>/.fssd/tmp) for the janitor: regular files not modified since a
// cutoff are removed. Nothing is followed — a link, a device or a directory
// in there is left alone, and a reserved directory that is itself a link is
// not entered.
package reserved

import (
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/janitor"
)

// subdirs are the reserved area's directories (adapters/localfs makes them).
var subdirs = []string{"stage", "tmp"}

// maxEntries bounds one directory's sweep.
const maxEntries = 100000

// cleaner is janitor.Cleaner over the local filesystem.
type cleaner struct{}

// New is the reserved-area cleaner.
func New() janitor.Cleaner { return cleaner{} }

func (cleaner) Clean(shareDir string, cutoff time.Time) (int, error) {
	total := 0
	for _, sub := range subdirs {
		n, err := cleanDir(filepath.Join(shareDir, fsys.ReservedName, sub), cutoff)
		total += n
		if err != nil {
			return total, err
		}
	}
	return total, nil
}

// cleanDir removes old regular files directly in dir; a missing dir is clean.
func cleanDir(dir string, cutoff time.Time) (int, error) {
	if st, err := os.Lstat(dir); errors.Is(err, fs.ErrNotExist) {
		return 0, nil
	} else if err != nil || !st.IsDir() {
		return 0, ErrNotDir
	}
	entries, err := os.ReadDir(dir)
	if err != nil {
		return 0, ErrNotDir
	}
	n := 0
	for i, e := range entries {
		if i >= maxEntries {
			break
		}
		if removeIfOld(filepath.Join(dir, e.Name()), cutoff) {
			n++
		}
	}
	return n, nil
}

// removeIfOld removes p when it is a regular file last modified before cutoff.
func removeIfOld(p string, cutoff time.Time) bool {
	st, err := os.Lstat(p)
	if err != nil || !st.Mode().IsRegular() || !st.ModTime().Before(cutoff) {
		return false
	}
	return os.Remove(p) == nil
}
